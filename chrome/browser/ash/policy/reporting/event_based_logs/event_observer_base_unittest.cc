// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/reporting/event_based_logs/event_observer_base.h"

#include <memory>
#include <optional>
#include <string>

#include "ash/constants/ash_policy_pref_names.h"
#include "base/json/values_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/ash/policy/reporting/event_based_logs/event_based_log_uploader.h"
#include "chrome/browser/ash/policy/reporting/event_based_logs/event_based_log_utils.h"
#include "chrome/browser/policy/messaging_layer/proto/synced/log_upload_event.pb.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/support_tool/data_collection_module.pb.h"
#include "chrome/browser/support_tool/data_collector_type_set.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::Hours;

namespace {

// Fake implementation of `EventBasedLogUploader` for the ease of testing.
class FakeLogUploader : public policy::EventBasedLogUploader {
 public:
  ~FakeLogUploader() override = default;

  void UploadEventBasedLogs(support_tool::DataCollectorTypeSet data_collectors,
                            ash::reporting::TriggerEventType event_type,
                            std::optional<std::string> upload_id,
                            UploadCallback on_upload_completed) override {
    std::move(on_upload_completed).Run(reporting::Status::StatusOK());
  }
};

// A fake implementation of `EventObserverBase` for testing.
class TestEventObserver : public policy::EventObserverBase {
 public:
  explicit TestEventObserver(PrefService* local_state)
      : EventObserverBase(local_state) {
    SetLogUploaderForTesting(std::make_unique<FakeLogUploader>());
  }

  ash::reporting::TriggerEventType GetEventType() const override {
    return ash::reporting::TriggerEventType::FATAL_CRASH;
  }

  support_tool::DataCollectorTypeSet GetDataCollectorTypes() const override {
    return {support_tool::DataCollectorType::CHROME_INTERNAL,
            support_tool::DataCollectorType::CHROMEOS_NETWORK_HEALTH};
  }
};

class EventObserverBaseTest : public testing::Test {
 public:
  EventObserverBaseTest() = default;

  void SetLastUploadTime(const std::string event_name,
                         base::Time last_upload_time) {
    TestingBrowserProcess::GetGlobal()->local_state()->SetDict(
        ash::prefs::kEventBasedLogLastUploadTimes,
        base::DictValue().Set(event_name, base::TimeToValue(last_upload_time)));
  }

 protected:
  base::HistogramTester histogram_tester_;

 private:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

}  // namespace

TEST_F(EventObserverBaseTest, SuccessfulFirstUpload) {
  TestEventObserver event_observer(
      TestingBrowserProcess::GetGlobal()->local_state());
  base::test::TestFuture<policy::EventBasedUploadStatus> test_future;
  event_observer.TriggerLogUpload(policy::GenerateEventBasedLogUploadId(),
                                  test_future.GetCallback());
  ASSERT_EQ(test_future.Take(), policy::EventBasedUploadStatus::kSuccess);
  histogram_tester_.ExpectUniqueSample(policy::kEventLogUploadAllHistogram,
                                       policy::EventBasedUploadStatus::kSuccess,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      policy::kEventLogUploadTypeFatalCrashHistogram,
      policy::EventBasedUploadStatus::kSuccess, 1);
}

TEST_F(EventObserverBaseTest, SuccessfulUploadAfterTimeLimit) {
  TestEventObserver event_observer(
      TestingBrowserProcess::GetGlobal()->local_state());

  // Set last upload time as more than the default time limit (24 hours).
  SetLastUploadTime(event_observer.GetEventName(),
                    base::Time::NowFromSystemTime() - Hours(25));

  base::test::TestFuture<policy::EventBasedUploadStatus> test_future;
  event_observer.TriggerLogUpload(policy::GenerateEventBasedLogUploadId(),
                                  test_future.GetCallback());
  ASSERT_EQ(test_future.Take(), policy::EventBasedUploadStatus::kSuccess);
  histogram_tester_.ExpectUniqueSample(policy::kEventLogUploadAllHistogram,
                                       policy::EventBasedUploadStatus::kSuccess,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      policy::kEventLogUploadTypeFatalCrashHistogram,
      policy::EventBasedUploadStatus::kSuccess, 1);
}

TEST_F(EventObserverBaseTest, DeclinedUploadBeforeTimeLimit) {
  TestEventObserver event_observer(
      TestingBrowserProcess::GetGlobal()->local_state());

  // Set last upload time as less than the default time limit (24 hours).
  SetLastUploadTime(event_observer.GetEventName(),
                    base::Time::NowFromSystemTime() - Hours(22));

  base::test::TestFuture<policy::EventBasedUploadStatus> test_future;
  event_observer.TriggerLogUpload(policy::GenerateEventBasedLogUploadId(),
                                  test_future.GetCallback());
  ASSERT_EQ(test_future.Take(), policy::EventBasedUploadStatus::kDeclined);
  histogram_tester_.ExpectUniqueSample(
      policy::kEventLogUploadAllHistogram,
      policy::EventBasedUploadStatus::kDeclined, 1);
  histogram_tester_.ExpectUniqueSample(
      policy::kEventLogUploadTypeFatalCrashHistogram,
      policy::EventBasedUploadStatus::kDeclined, 1);
}

TEST_F(EventObserverBaseTest, DeclinedUploadForDifferentEventType) {
  TestEventObserver event_observer(
      TestingBrowserProcess::GetGlobal()->local_state());

  // Set last upload time for a different event type as less than the default
  // time limit (24 hours).
  SetLastUploadTime("TRIGGER_EVENT_TYPE_OTHER",
                    base::Time::NowFromSystemTime() - Hours(22));

  base::test::TestFuture<policy::EventBasedUploadStatus> test_future;
  event_observer.TriggerLogUpload(policy::GenerateEventBasedLogUploadId(),
                                  test_future.GetCallback());
  ASSERT_EQ(test_future.Take(), policy::EventBasedUploadStatus::kSuccess);
  histogram_tester_.ExpectUniqueSample(policy::kEventLogUploadAllHistogram,
                                       policy::EventBasedUploadStatus::kSuccess,
                                       1);
  histogram_tester_.ExpectUniqueSample(
      policy::kEventLogUploadTypeFatalCrashHistogram,
      policy::EventBasedUploadStatus::kSuccess, 1);
}
