// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/report_uploader.h"

#include <array>
#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/device_signals/core/common/signals_features.h"
#include "components/enterprise/browser/reporting/report_generation_config.h"
#include "components/enterprise/browser/reporting/report_request.h"
#include "components/enterprise/browser/reporting/report_type.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "device_management_backend.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::Eq;
using ::testing::InSequence;
using ::testing::Property;
using ::testing::WithArgs;

namespace em = enterprise_management;

namespace enterprise_reporting {
namespace {
constexpr const auto kBrowserVersionNames =
    std::to_array<const char*>({"name1", "name2"});
constexpr char kResponseMetricsName[] = "Enterprise.CloudReportingResponse";
constexpr std::pair<ReportType, SecuritySignalsMode>
    kUploadResultSuffixTestParams[] = {
        {ReportType::kBrowser, SecuritySignalsMode::kNoSignals},
        {ReportType::kBrowserVersion, SecuritySignalsMode::kNoSignals},
        {ReportType::kProfileReport, SecuritySignalsMode::kNoSignals},
        {ReportType::kProfileReport, SecuritySignalsMode::kSignalsAttached},
        {ReportType::kProfileReport, SecuritySignalsMode::kSignalsOnly}};

// Returns a function that schedules a callback it is passed as second parameter
// with the given result. Useful to test `UploadReport` function.
auto ScheduleResponse(policy::CloudPolicyClient::Result result) {
  return [result](auto /*report*/, auto callback) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), result));
  };
}

// Returns a function that schedules a callback it is passed as second parameter
// with the given result. Useful to test `UploadReport` function.
auto ScheduleProfileResponse(policy::CloudPolicyClient::Result result) {
  return [result](bool /*use_cookies*/, auto /*report*/, auto callback) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), result));
  };
}

ReportGenerationConfig CreateSignalsOnlyProfileConfig() {
  return ReportGenerationConfig(ReportTrigger::kTriggerProfileOpened,
                                ReportType::kProfileReport,
                                SecuritySignalsMode::kSignalsOnly,
                                /*use_cookies=*/false);
}

ReportRequestQueue CreateSingleProfileRequestQueue() {
  ReportRequestQueue requests;
  requests.push(std::make_unique<ReportRequest>(ReportType::kProfileReport));
  return requests;
}

}  // namespace

class ReportUploaderTest : public ::testing::Test {
 public:
  // Different CloudPolicyClient functions will be used in test cases based
  // on the current operation system. They share same retry and error handling
  // behaviors provided by ReportUploader.
#if BUILDFLAG(IS_CHROMEOS)
#define UploadReport UploadChromeOsUserReport
#else
#define UploadReport UploadChromeDesktopReport
#endif

  ReportUploaderTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    CreateUploader(0);
  }

  ReportUploaderTest(const ReportUploaderTest&) = delete;
  ReportUploaderTest& operator=(const ReportUploaderTest&) = delete;

  ~ReportUploaderTest() override = default;

  void UploadReportAndSetExpectation(
      int number_of_request,
      ReportUploader::ReportStatus expected_status,
      SecuritySignalsMode security_signals_mode =
          SecuritySignalsMode::kNoSignals) {
    DCHECK_LE(number_of_request, 2)
        << "Please update kBrowserVersionNames above.";
    ReportRequestQueue requests;
    for (int i = 0; i < number_of_request; i++) {
      auto request = std::make_unique<ReportRequest>(GetReportType());
      em::BrowserReport* browser_report;
      switch (GetReportType()) {
        case ReportType::kBrowser:
        case ReportType::kBrowserVersion:
          browser_report =
              request->GetDeviceReportRequest().mutable_browser_report();
          break;
        case ReportType::kProfileReport:
          browser_report =
              request->GetChromeProfileReportRequest().mutable_browser_report();
          break;
      }
      browser_report->set_browser_version(kBrowserVersionNames[i]);
      requests.push(std::move(request));
    }
    has_responded_ = false;
    uploader_->SetRequestAndUpload(
        ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                               security_signals_mode, use_cookies_),
        std::move(requests),
        base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                       base::Unretained(this), expected_status));
  }

  virtual ReportType GetReportType() { return ReportType::kBrowser; }

  void OnReportUploaded(ReportUploader::ReportStatus expected_status,
                        ReportUploader::ReportStatus actuall_status) {
    EXPECT_EQ(expected_status, actuall_status);
    has_responded_ = true;
  }

  void CreateUploader(int retry_count) {
    uploader_ = std::make_unique<ReportUploader>(&client_, retry_count);
  }

  // Forwards to send next request and get response.
  void RunNextTask() {
    task_environment_.FastForwardBy(
        task_environment_.NextMainThreadPendingTaskDelay());
  }

  // Verifies the retried is delayed properly.
  void VerifyRequestDelay(int delay_seconds) {
    if (delay_seconds == 0) {
      EXPECT_EQ(base::TimeDelta(),
                task_environment_.NextMainThreadPendingTaskDelay());
      return;
    }
    EXPECT_GE(base::Seconds(delay_seconds),
              task_environment_.NextMainThreadPendingTaskDelay());
    EXPECT_LE(base::Seconds(static_cast<int>(delay_seconds * 0.9)),
              task_environment_.NextMainThreadPendingTaskDelay());
  }

  base::test::TaskEnvironment task_environment_;

  std::unique_ptr<ReportUploader> uploader_;
  ::testing::StrictMock<policy::MockCloudPolicyClient> client_;
  bool has_responded_ = false;
  bool use_cookies_ = false;
  base::HistogramTester histogram_tester_;
};

class ReportUploaderTestWithTransientError
    : public ReportUploaderTest,
      public ::testing::WithParamInterface<policy::DeviceManagementStatus> {};

class ReportUploaderTestWithProfileReportType : public ReportUploaderTest {
 public:
  ReportType GetReportType() override { return ReportType::kProfileReport; }
};

class ReportUploaderTestWithReportType
    : public ReportUploaderTest,
      public ::testing::WithParamInterface<ReportType> {
 public:
  ReportType GetReportType() override { return GetParam(); }
};

TEST_P(ReportUploaderTestWithReportType, NotRegisteredStopsUploading) {
  CreateUploader(/*retry_count=*/1);
  const auto result = policy::CloudPolicyClient::Result(
      policy::CloudPolicyClient::NotRegistered());
  if (GetReportType() == ReportType::kProfileReport) {
    EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
        .WillOnce(ScheduleProfileResponse(result));
  } else {
    EXPECT_CALL(client_, UploadReport).WillOnce(ScheduleResponse(result));
  }
  UploadReportAndSetExpectation(/*number_of_request=*/2,
                                ReportUploader::kPersistentError);
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kOtherError, 1);
}

TEST_F(ReportUploaderTest, NotRegisteredCallbackCanDeleteUploader) {
  EXPECT_CALL(client_, UploadReport).WillOnce([](auto report, auto callback) {
    std::move(callback).Run(policy::CloudPolicyClient::Result(
        policy::CloudPolicyClient::NotRegistered()));
  });
  ReportRequestQueue requests;
  requests.push(std::make_unique<ReportRequest>(GetReportType()));
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                             SecuritySignalsMode::kNoSignals, use_cookies_),
      std::move(requests),
      base::BindLambdaForTesting([&](ReportUploader::ReportStatus status) {
        EXPECT_EQ(ReportUploader::kPersistentError, status);
        uploader_.reset();
      }));
  EXPECT_FALSE(uploader_);
  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kOtherError, 1);
}

TEST_F(ReportUploaderTest, PersistentError) {
  CreateUploader(/* retry_count = */ 1);
  EXPECT_CALL(client_, UploadReport)
      .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_SERVICE_DEVICE_NOT_FOUND)));
  UploadReportAndSetExpectation(/*number_of_request=*/2,
                                ReportUploader::kPersistentError);
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kOtherError, 1);
  ::testing::Mock::VerifyAndClearExpectations(&client_);
}

TEST_F(ReportUploaderTest, RequestTooBigError) {
  CreateUploader(/* *retry_count = */ 2);
  EXPECT_CALL(client_, UploadReport)
      .Times(2)
      .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_REQUEST_TOO_LARGE)))
      .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_REQUEST_TOO_LARGE)));
  UploadReportAndSetExpectation(/*number_of_request=*/2,
                                ReportUploader::kSuccess);
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kRequestTooLargeError,
      2);
  ::testing::Mock::VerifyAndClearExpectations(&client_);
}

TEST_F(ReportUploaderTest, RetryAndSuccess) {
  EXPECT_CALL(client_, UploadReport)
      .Times(2)
      .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)))
      .WillOnce(ScheduleResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  CreateUploader(/* retry_count = */ 1);
  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kSuccess);
  RunNextTask();

  // No response, request is retried.
  EXPECT_FALSE(has_responded_);
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  ::testing::Mock::VerifyAndClearExpectations(&client_);
  histogram_tester_.ExpectTotalCount(kResponseMetricsName, 2);
  histogram_tester_.ExpectBucketCount(kResponseMetricsName,
                                      ReportResponseMetricsStatus::kSuccess, 1);
  histogram_tester_.ExpectBucketCount(
      kResponseMetricsName, ReportResponseMetricsStatus::kTemporaryServerError,
      1);
}

TEST_F(ReportUploaderTest, RetryAndFailedWithPersistentError) {
  EXPECT_CALL(client_, UploadReport)
      .Times(1)
      .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));
  CreateUploader(/* retry_count = */ 1);
  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kPersistentError);
  RunNextTask();

  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kTemporaryServerError,
      1);

  // No response, request is retried.
  EXPECT_FALSE(has_responded_);
  // Error is changed.
  EXPECT_CALL(client_, UploadReport)
      .Times(1)
      .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_SERVICE_DEVICE_NOT_FOUND)));
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  ::testing::Mock::VerifyAndClearExpectations(&client_);
  histogram_tester_.ExpectTotalCount(kResponseMetricsName, 2);
  histogram_tester_.ExpectBucketCount(
      kResponseMetricsName, ReportResponseMetricsStatus::kOtherError, 1);
}

TEST_F(ReportUploaderTest, RetryAndFailedWithTransientError) {
  EXPECT_CALL(client_, UploadReport)
      .Times(2)
      .WillRepeatedly(ScheduleResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));
  CreateUploader(/* retry_count = */ 1);
  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kTransientError);
  RunNextTask();

  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kTemporaryServerError,
      1);

  // No response, request is retried.
  EXPECT_FALSE(has_responded_);
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kTemporaryServerError,
      2);
  ::testing::Mock::VerifyAndClearExpectations(&client_);
}

TEST_F(ReportUploaderTest, MultipleReports) {
  {
    InSequence s;
    // First report
    EXPECT_CALL(
        client_,
        UploadReport(
            Pointee(Property(
                &ReportRequest::DeviceReportRequestProto::browser_report,
                Property(&em::BrowserReport::browser_version,
                         Eq(kBrowserVersionNames[0])))),
            _))
        .Times(3)
        .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
            policy::DM_STATUS_TEMPORARY_UNAVAILABLE)))
        .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
            policy::DM_STATUS_TEMPORARY_UNAVAILABLE)))
        .WillOnce(ScheduleResponse(
            policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
    // Second report
    EXPECT_CALL(
        client_,
        UploadReport(
            Pointee(Property(
                &ReportRequest::DeviceReportRequestProto::browser_report,
                Property(&em::BrowserReport::browser_version,
                         Eq(kBrowserVersionNames[1])))),
            _))
        .Times(2)
        .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
            policy::DM_STATUS_TEMPORARY_UNAVAILABLE)))
        .WillOnce(ScheduleResponse(policy::CloudPolicyClient::Result(
            policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));
  }
  CreateUploader(/* retry_count = */ 2);
  UploadReportAndSetExpectation(/*number_of_request=*/2,
                                ReportUploader::kTransientError);

  // The first request has no delay.
  VerifyRequestDelay(0);
  RunNextTask();

  // The first retry is delayed between 108 to 120 seconds.
  VerifyRequestDelay(120);
  RunNextTask();

  // The second retry is delayed between 216 to 240 seconds.
  VerifyRequestDelay(240);
  RunNextTask();

  // Request is succeeded, send the next request And its first retry is delayed
  // between 216 to 240 seconds because there were 2 failures.
  VerifyRequestDelay(240);
  RunNextTask();

  // And we failed again, reach maximum retries count.
  EXPECT_TRUE(has_responded_);

  ::testing::Mock::VerifyAndClearExpectations(&client_);
}

TEST_F(ReportUploaderTestWithProfileReportType, ProfileReportWithCookies) {
  use_cookies_ = true;

  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/true, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));

  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kSuccess);

  RunNextTask();
  EXPECT_TRUE(has_responded_);
}

class MockReportUploaderListener : public ReportUploader::Listener {
 public:
  MOCK_METHOD(void,
              OnReportWillRetry,
              (const ReportGenerationConfig& config),
              (override));
};

// Tests that the listener is notified when ReportUploader retries.
TEST_F(ReportUploaderTestWithProfileReportType, ListenerNotifiedOnRetry) {
  CreateUploader(/* retry_count = */ 1);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);

  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));

  EXPECT_CALL(listener, OnReportWillRetry(_))
      .WillOnce([&](const ReportGenerationConfig& config) {
        ReportRequestQueue requests;
        requests.push(
            std::make_unique<ReportRequest>(ReportType::kProfileReport));
        uploader_->SetRequestAndUpload(
            config, std::move(requests),
            base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                           base::Unretained(this), ReportUploader::kSuccess));
      });

  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kSuccess,
                                SecuritySignalsMode::kSignalsAttached);
  RunNextTask();
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  uploader_->RemoveListener(&listener);
}

// Tests that removing the listener while retry timer is running stops the timer
// and does not upload after the timer fires.
TEST_F(ReportUploaderTestWithProfileReportType, RemoveListenerStopsRetryTimer) {
  CreateUploader(/* retry_count = */ 1);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);

  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));

  EXPECT_CALL(listener, OnReportWillRetry(_)).Times(0);

  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kSuccess,
                                SecuritySignalsMode::kSignalsAttached);
  RunNextTask();

  // Upload failed and retry timer is running. Now remove listener.
  uploader_->RemoveListener(&listener);

  // Fast forward past the retry timer. Listener should not be notified and
  // no unexpected upload or crash should occur.
  RunNextTask();
}

TEST_F(ReportUploaderTestWithProfileReportType,
       ScheduleRetryNotifiesListenerWithoutUploading) {
  CreateUploader(/*retry_count=*/1);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);
  ReportGenerationConfig config = CreateSignalsOnlyProfileConfig();

  EXPECT_CALL(client_, UploadChromeProfileReport(_, _, _)).Times(0);
  EXPECT_CALL(listener, OnReportWillRetry(config)).Times(1);

  uploader_->ScheduleRetry(
      config, /*has_attempted_upload=*/false,
      base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                     base::Unretained(this), ReportUploader::kSuccess));
  EXPECT_FALSE(has_responded_);
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_FALSE(has_responded_);
  uploader_->RemoveListener(&listener);
}

TEST_F(ReportUploaderTestWithProfileReportType,
       ScheduleRetryExhaustedWithoutUploadSkipsMetric) {
  CreateUploader(/*retry_count=*/0);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);
  ReportGenerationConfig config = CreateSignalsOnlyProfileConfig();

  EXPECT_CALL(client_, UploadChromeProfileReport(_, _, _)).Times(0);
  EXPECT_CALL(listener, OnReportWillRetry(_)).Times(0);

  base::test::TestFuture<ReportUploader::ReportStatus> result;
  uploader_->ScheduleRetry(
      config, /*has_attempted_upload=*/false,
      base::BindLambdaForTesting([&](ReportUploader::ReportStatus s) {
        uploader_.reset();
        result.SetValue(s);
      }));
  ASSERT_TRUE(result.IsReady());
  EXPECT_EQ(result.Get(), ReportUploader::kTransientError);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.CloudReporting.ReportUploadResult.ProfileSignalsOnly", 0);
}

TEST_F(ReportUploaderTestWithProfileReportType,
       ScheduleRetrySharesBackoffAndBudgetWithUpload) {
  CreateUploader(/*retry_count=*/2);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);
  ReportGenerationConfig config = CreateSignalsOnlyProfileConfig();
  base::test::TestFuture<ReportUploader::ReportStatus> result;

  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));
  EXPECT_CALL(listener, OnReportWillRetry(config))
      .Times(2)
      .WillRepeatedly([&](const ReportGenerationConfig& retry_config) {
        uploader_->SetListener(&listener);
        uploader_->ScheduleRetry(retry_config, /*has_attempted_upload=*/true,
                                 result.GetCallback());
      });

  uploader_->SetRequestAndUpload(config, CreateSingleProfileRequestQueue(),
                                 base::DoNothing());
  // Failure 1 (upload 503): initial backoff is [1.8m, 2m].
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(result.IsReady());
  // Fires retry 1 -> ScheduleRetry (failure 2): backoff is [3.6m, 4m].
  task_environment_.FastForwardBy(base::Minutes(2));
  EXPECT_FALSE(result.IsReady());
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_FALSE(result.IsReady());
  // Fires retry 2 -> ScheduleRetry (failure 3 > 2): exhausts synchronously and
  // still records kTransientError because an upload was attempted.
  task_environment_.FastForwardBy(base::Minutes(2));
  ASSERT_TRUE(result.IsReady());
  EXPECT_EQ(result.Get(), ReportUploader::kTransientError);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.CloudReporting.ReportUploadResult.ProfileSignalsOnly",
      ReportUploader::ReportStatus::kTransientError, 1);
  uploader_->RemoveListener(&listener);
}

TEST_F(ReportUploaderTestWithProfileReportType,
       ScheduleRetryRemoveListenerCancelsTimerWithoutUploading) {
  CreateUploader(/*retry_count=*/2);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);
  ReportGenerationConfig config = CreateSignalsOnlyProfileConfig();
  base::test::TestFuture<ReportUploader::ReportStatus> result;

  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));
  EXPECT_CALL(listener, OnReportWillRetry(config))
      .WillOnce([&](const ReportGenerationConfig& retry_config) {
        uploader_->SetListener(&listener);
        uploader_->ScheduleRetry(retry_config, /*has_attempted_upload=*/true,
                                 result.GetCallback());
      });

  uploader_->SetRequestAndUpload(config, CreateSingleProfileRequestQueue(),
                                 base::DoNothing());
  task_environment_.FastForwardBy(base::Minutes(3));

  uploader_->RemoveListener(&listener);
  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(result.IsReady());
}

TEST_F(ReportUploaderTestWithProfileReportType,
       ScheduleRetryIgnoresUploadFromDiscardedCycle) {
  CreateUploader(/*retry_count=*/1);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);
  ReportGenerationConfig config = CreateSignalsOnlyProfileConfig();

  // A cycle uploads, fails transiently, and is discarded by the listener when
  // the backoff expires, without the uploader sending a response.
  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));
  EXPECT_CALL(listener, OnReportWillRetry(config));
  uploader_->SetRequestAndUpload(config, CreateSingleProfileRequestQueue(),
                                 base::DoNothing());
  task_environment_.FastForwardBy(base::Minutes(3));
  ::testing::Mock::VerifyAndClearExpectations(&listener);

  // The next cycle exhausts the shared retry budget on a challenge failure
  // before uploading, so it records no upload result.
  uploader_->SetListener(&listener);
  base::test::TestFuture<ReportUploader::ReportStatus> result;
  uploader_->ScheduleRetry(config, /*has_attempted_upload=*/false,
                           result.GetCallback());
  ASSERT_TRUE(result.IsReady());
  EXPECT_EQ(result.Get(), ReportUploader::kTransientError);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.CloudReporting.ReportUploadResult.ProfileSignalsOnly", 0);
}

TEST_F(ReportUploaderTestWithProfileReportType,
       ScheduleRetryThenUploadRecordsRequestSize) {
  CreateUploader(/*retry_count=*/1);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);
  ReportGenerationConfig config = CreateSignalsOnlyProfileConfig();
  base::test::TestFuture<ReportUploader::ReportStatus> result;

  // After a challenge retry, the cycle's first upload records its size even
  // though the backoff failure count is no longer zero.
  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  EXPECT_CALL(listener, OnReportWillRetry(config))
      .WillOnce([&](const ReportGenerationConfig& retry_config) {
        uploader_->SetListener(&listener);
        uploader_->SetRequestAndUpload(retry_config,
                                       CreateSingleProfileRequestQueue(),
                                       result.GetCallback());
      });

  uploader_->ScheduleRetry(config, /*has_attempted_upload=*/false,
                           base::DoNothing());
  task_environment_.FastForwardBy(base::Minutes(3));
  ASSERT_TRUE(result.IsReady());
  EXPECT_EQ(result.Get(), ReportUploader::kSuccess);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.CloudReportingRequestSize.Profile",
      /*report size floor to KB*/ 0, 1);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.CloudReporting.ReportUploadResult.ProfileSignalsOnly",
      ReportUploader::ReportStatus::kSuccess, 1);
  uploader_->RemoveListener(&listener);
}

TEST_F(ReportUploaderTestWithProfileReportType,
       RequestSizeRecordedForFirstUploadAfterDiscardedCycle) {
  CreateUploader(/*retry_count=*/1);
  MockReportUploaderListener listener;
  uploader_->SetListener(&listener);
  ReportGenerationConfig config = CreateSignalsOnlyProfileConfig();

  // A cycle uploads, fails transiently, and is discarded by the listener when
  // the backoff expires. Removing the listener ends that cycle.
  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  EXPECT_CALL(listener, OnReportWillRetry(config));
  uploader_->SetRequestAndUpload(config, CreateSingleProfileRequestQueue(),
                                 base::DoNothing());
  task_environment_.FastForwardBy(base::Minutes(3));
  uploader_->RemoveListener(&listener);

  // The next cycle's first upload records its size even though the backoff
  // failure count is no longer zero.
  base::test::TestFuture<ReportUploader::ReportStatus> result;
  uploader_->SetRequestAndUpload(config, CreateSingleProfileRequestQueue(),
                                 result.GetCallback());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(result.IsReady());
  EXPECT_EQ(result.Get(), ReportUploader::kSuccess);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.CloudReportingRequestSize.Profile",
      /*report size floor to KB*/ 0, 2);
}

// Tests that RemoveListener stops the retry timer even when listener_ was
// nullptr (e.g. for reports without security signals).
TEST_F(ReportUploaderTestWithProfileReportType,
       RemoveListenerStopsRetryTimerWhenNoListenerSet) {
  CreateUploader(/* retry_count = */ 1);

  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .WillOnce(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));

  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kSuccess,
                                SecuritySignalsMode::kNoSignals);
  RunNextTask();

  // Upload failed and retry timer is running with no listener set.
  MockReportUploaderListener mock_listener;
  uploader_->RemoveListener(&mock_listener);

  // Fast forward past the retry timer. No retry upload should be triggered.
  RunNextTask();
}

// Tests that SetRequestAndUpload with an empty queue completes without
// crashing.
TEST_F(ReportUploaderTestWithProfileReportType, UploadEmptyRequestsQueue) {
  CreateUploader(/* retry_count = */ 1);

  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .Times(0);

  UploadReportAndSetExpectation(/*number_of_request=*/0,
                                ReportUploader::kSuccess,
                                SecuritySignalsMode::kNoSignals);
  RunNextTask();
  EXPECT_TRUE(has_responded_);
}

// Tests that internal retries are not skipped if the feature is enabled but
// the report has no security signals.
TEST_F(ReportUploaderTestWithProfileReportType,
       RetryNotSkippedWhenFeatureEnabledAndNoSignals) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_signals::features::kCertificateCollectionEnabled);
  EXPECT_CALL(client_, UploadChromeProfileReport(/*use_cookies=*/false, _, _))
      .Times(2)
      .WillRepeatedly(ScheduleProfileResponse(policy::CloudPolicyClient::Result(
          policy::DM_STATUS_TEMPORARY_UNAVAILABLE)));
  CreateUploader(/* retry_count = */ 1);
  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kTransientError,
                                SecuritySignalsMode::kNoSignals);
  RunNextTask();
  EXPECT_FALSE(has_responded_);
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  ::testing::Mock::VerifyAndClearExpectations(&client_);
}

// Verified three DM server error that is transient.
TEST_P(ReportUploaderTestWithTransientError, WithoutRetry) {
  EXPECT_CALL(client_, UploadReport)
      .WillOnce(
          ScheduleResponse(policy::CloudPolicyClient::Result(GetParam())));
  UploadReportAndSetExpectation(/*number_of_request=*/2,
                                ReportUploader::kTransientError);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(has_responded_);
  ::testing::Mock::VerifyAndClearExpectations(&client_);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ReportUploaderTestWithTransientError,
    ::testing::Values(policy::DM_STATUS_REQUEST_FAILED,
                      policy::DM_STATUS_TEMPORARY_UNAVAILABLE,
                      policy::DM_STATUS_SERVICE_TOO_MANY_REQUESTS));

TEST_P(ReportUploaderTestWithReportType, Success) {
  switch (GetReportType()) {
    case ReportType::kBrowser:
    case ReportType::kBrowserVersion:
      EXPECT_CALL(client_, UploadReport)
          .WillOnce(ScheduleResponse(
              policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
      break;
    case ReportType::kProfileReport:
      EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
          .WillOnce(ScheduleProfileResponse(
              policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
      break;
  }

  UploadReportAndSetExpectation(/*number_of_request=*/1,
                                ReportUploader::kSuccess);
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(
      kResponseMetricsName, ReportResponseMetricsStatus::kSuccess, 1);

  histogram_tester_.ExpectUniqueSample(
      base::StrCat({"Enterprise.CloudReportingRequestSize.",
                    GetReportTypeMetricSuffix(GetReportType())}),
      /*report size floor to KB*/ 0, 1);

  ::testing::Mock::VerifyAndClearExpectations(&client_);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ReportUploaderTestWithReportType,
                         ::testing::Values(ReportType::kBrowser,
                                           ReportType::kBrowserVersion,
                                           ReportType::kProfileReport));

class ReportUploaderPolicyStatusTest
    : public ReportUploaderTest,
      public ::testing::WithParamInterface<SecuritySignalsMode> {
 public:
  ReportType GetReportType() override { return ReportType::kProfileReport; }

  void SetUpProfileInfoWithPolicies(ReportRequestQueue& requests,
                                    int num_user_cloud,
                                    int num_other,
                                    bool merged_user_cloud,
                                    bool merged_other) {
    auto request = std::make_unique<ReportRequest>(GetReportType());
    em::BrowserReport* browser_report =
        request->GetChromeProfileReportRequest().mutable_browser_report();
    browser_report->set_browser_version("name1");
    em::ChromeUserProfileInfo* profile_info =
        browser_report->add_chrome_user_profile_infos();

    for (int i = 0; i < num_user_cloud; ++i) {
      em::Policy* policy = profile_info->add_chrome_policies();
      policy->set_source(em::Policy_PolicySource_SOURCE_CLOUD);
      policy->set_scope(em::Policy_PolicyScope_SCOPE_USER);
    }

    for (int i = 0; i < num_other; ++i) {
      em::Policy* policy = profile_info->add_chrome_policies();
      policy->set_source(em::Policy_PolicySource_SOURCE_PLATFORM);
      policy->set_scope(em::Policy_PolicyScope_SCOPE_MACHINE);
    }

    if (merged_user_cloud) {
      em::Policy* policy = profile_info->add_chrome_policies();
      policy->set_source(em::Policy_PolicySource_SOURCE_MERGED);
      em::Policy* conflict1 = policy->add_conflicts();
      conflict1->set_source(em::Policy_PolicySource_SOURCE_CLOUD);
      conflict1->set_scope(em::Policy_PolicyScope_SCOPE_USER);
      em::Policy* conflict2 = policy->add_conflicts();
      conflict2->set_source(em::Policy_PolicySource_SOURCE_PLATFORM);
      conflict2->set_scope(em::Policy_PolicyScope_SCOPE_MACHINE);
    }

    if (merged_other) {
      em::Policy* policy = profile_info->add_chrome_policies();
      policy->set_source(em::Policy_PolicySource_SOURCE_MERGED);
      em::Policy* conflict1 = policy->add_conflicts();
      conflict1->set_source(em::Policy_PolicySource_SOURCE_PLATFORM);
      conflict1->set_scope(em::Policy_PolicyScope_SCOPE_MACHINE);
      em::Policy* conflict2 = policy->add_conflicts();
      conflict2->set_source(em::Policy_PolicySource_SOURCE_PLATFORM);
      conflict2->set_scope(em::Policy_PolicyScope_SCOPE_USER);
    }

    requests.push(std::move(request));
  }

  std::string GetHistogramName() {
    switch (GetParam()) {
      case SecuritySignalsMode::kNoSignals:
        return "Enterprise.CloudReportingPolicyStatus.Profile.NoSignals";
      case SecuritySignalsMode::kSignalsAttached:
        return "Enterprise.CloudReportingPolicyStatus.Profile.SignalsAttached";
      case SecuritySignalsMode::kSignalsOnly:
        return "Enterprise.CloudReportingPolicyStatus.Profile.SignalsOnly";
    }
  }

  std::string GetProfileCountHistogramName() {
    switch (GetParam()) {
      case SecuritySignalsMode::kNoSignals:
        return "Enterprise.CloudReportingProfileCount.Profile.NoSignals";
      case SecuritySignalsMode::kSignalsAttached:
        return "Enterprise.CloudReportingProfileCount.Profile.SignalsAttached";
      case SecuritySignalsMode::kSignalsOnly:
        return "Enterprise.CloudReportingProfileCount.Profile.SignalsOnly";
    }
  }
};

TEST_P(ReportUploaderPolicyStatusTest, NoPolicySet) {
  EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  ReportRequestQueue requests;
  SetUpProfileInfoWithPolicies(requests, 0, 0, false, false);
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                             GetParam(), use_cookies_),
      std::move(requests),
      base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                     base::Unretained(this), ReportUploader::kSuccess));
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(GetHistogramName(), 0 /* kNoPolicySet */,
                                       1);
  histogram_tester_.ExpectUniqueSample(GetProfileCountHistogramName(), 1, 1);
}

TEST_P(ReportUploaderPolicyStatusTest, UserCloudPolicySetOnly) {
  EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  ReportRequestQueue requests;
  SetUpProfileInfoWithPolicies(requests, 1, 0, false, false);
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                             GetParam(), use_cookies_),
      std::move(requests),
      base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                     base::Unretained(this), ReportUploader::kSuccess));
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(GetHistogramName(),
                                       1 /* kUserCloudPolicySetOnly */, 1);
  histogram_tester_.ExpectUniqueSample(GetProfileCountHistogramName(), 1, 1);
}

TEST_P(ReportUploaderPolicyStatusTest, OtherPolicySetOnly) {
  EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  ReportRequestQueue requests;
  SetUpProfileInfoWithPolicies(requests, 0, 1, false, false);
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                             GetParam(), use_cookies_),
      std::move(requests),
      base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                     base::Unretained(this), ReportUploader::kSuccess));
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(GetHistogramName(),
                                       2 /* kOtherPolicySetOnly */, 1);
  histogram_tester_.ExpectUniqueSample(GetProfileCountHistogramName(), 1, 1);
}

TEST_P(ReportUploaderPolicyStatusTest, BothPolicySet) {
  EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  ReportRequestQueue requests;
  SetUpProfileInfoWithPolicies(requests, 1, 1, false, false);
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                             GetParam(), use_cookies_),
      std::move(requests),
      base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                     base::Unretained(this), ReportUploader::kSuccess));
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(GetHistogramName(),
                                       3 /* kBothPolicySet */, 1);
  histogram_tester_.ExpectUniqueSample(GetProfileCountHistogramName(), 1, 1);
}

TEST_P(ReportUploaderPolicyStatusTest, MergedUserCloudPolicy) {
  EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  ReportRequestQueue requests;
  SetUpProfileInfoWithPolicies(requests, 0, 0, true, false);
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                             GetParam(), use_cookies_),
      std::move(requests),
      base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                     base::Unretained(this), ReportUploader::kSuccess));
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(GetHistogramName(),
                                       3 /* kBothPolicySet */, 1);
  histogram_tester_.ExpectUniqueSample(GetProfileCountHistogramName(), 1, 1);
}

TEST_P(ReportUploaderPolicyStatusTest, MergedOtherPolicy) {
  EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
      .WillOnce(ScheduleProfileResponse(
          policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS)));
  ReportRequestQueue requests;
  SetUpProfileInfoWithPolicies(requests, 0, 0, false, true);
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                             GetParam(), use_cookies_),
      std::move(requests),
      base::BindOnce(&ReportUploaderTest::OnReportUploaded,
                     base::Unretained(this), ReportUploader::kSuccess));
  RunNextTask();
  EXPECT_TRUE(has_responded_);
  histogram_tester_.ExpectUniqueSample(GetHistogramName(),
                                       2 /* kOtherPolicySetOnly */, 1);
  histogram_tester_.ExpectUniqueSample(GetProfileCountHistogramName(), 1, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ReportUploaderPolicyStatusTest,
    ::testing::Values(SecuritySignalsMode::kNoSignals,
                      SecuritySignalsMode::kSignalsAttached,
                      SecuritySignalsMode::kSignalsOnly));

class ReportUploaderUploadResultTest : public ReportUploaderTest {
 public:
  using ClientResult = policy::CloudPolicyClient::Result;

  static constexpr char kHistogramName[] =
      "Enterprise.CloudReporting.ReportUploadResult.BrowserNoSignals";

  // Runs an upload cycle for a queue of `number_of_requests` reports, replaying
  // `responses` in order for each `UploadReport()` attempt.
  // `number_of_requests` is specified separately from `responses.size()`
  // because retried attempts produce multiple responses for a single request.
  void RunUpload(base::span<const ClientResult> responses,
                 int number_of_requests = 1,
                 int retry_count = 1) {
    CreateUploader(retry_count);
    {
      InSequence s;
      for (const auto& response : responses) {
        EXPECT_CALL(client_, UploadReport).WillOnce(ScheduleResponse(response));
      }
    }
    ReportRequestQueue requests;
    for (int i = 0; i < number_of_requests; ++i) {
      requests.push(std::make_unique<ReportRequest>(GetReportType()));
    }
    uploader_->SetRequestAndUpload(
        ReportGenerationConfig(ReportTrigger::kTriggerNone, GetReportType(),
                               SecuritySignalsMode::kNoSignals, use_cookies_),
        std::move(requests), base::DoNothing());
    task_environment_.FastForwardUntilNoTasksRemain();
  }
};

TEST_F(ReportUploaderUploadResultTest, MultiRequestQueueRecordsOnce) {
  RunUpload({ClientResult(policy::DM_STATUS_SUCCESS),
             ClientResult(policy::DM_STATUS_SUCCESS)},
            /*number_of_requests=*/2);
  histogram_tester_.ExpectUniqueSample(
      kHistogramName, ReportUploader::ReportStatus::kSuccess, 1);
}

TEST_F(ReportUploaderUploadResultTest, RetryThenSuccessRecordsOnce) {
  RunUpload({ClientResult(policy::DM_STATUS_TEMPORARY_UNAVAILABLE),
             ClientResult(policy::DM_STATUS_SUCCESS)});
  histogram_tester_.ExpectUniqueSample(
      kHistogramName, ReportUploader::ReportStatus::kSuccess, 1);
}

TEST_F(ReportUploaderUploadResultTest, RequestTooLargeRecordsSuccess) {
  RunUpload({ClientResult(policy::DM_STATUS_REQUEST_TOO_LARGE)});
  histogram_tester_.ExpectUniqueSample(
      kHistogramName, ReportUploader::ReportStatus::kSuccess, 1);
}

TEST_F(ReportUploaderUploadResultTest, RetriesExhaustedRecordsTransientError) {
  RunUpload({ClientResult(policy::DM_STATUS_TEMPORARY_UNAVAILABLE),
             ClientResult(policy::DM_STATUS_TEMPORARY_UNAVAILABLE)});
  histogram_tester_.ExpectUniqueSample(
      kHistogramName, ReportUploader::ReportStatus::kTransientError, 1);
}

TEST_F(ReportUploaderUploadResultTest, NotRegisteredRecordsPersistentError) {
  RunUpload({ClientResult(policy::CloudPolicyClient::NotRegistered())});
  histogram_tester_.ExpectUniqueSample(
      kHistogramName, ReportUploader::ReportStatus::kPersistentError, 1);
}

TEST_F(ReportUploaderUploadResultTest, PersistentError) {
  RunUpload({ClientResult(policy::DM_STATUS_SERVICE_DEVICE_NOT_FOUND)});
  histogram_tester_.ExpectUniqueSample(
      kHistogramName, ReportUploader::ReportStatus::kPersistentError, 1);
}

TEST_F(ReportUploaderUploadResultTest, EmptyQueueDoesNotRecordMetric) {
  RunUpload({}, /*number_of_requests=*/0);
  histogram_tester_.ExpectTotalCount(kHistogramName, 0);
}

class ReportUploaderUploadResultSuffixTest
    : public ReportUploaderTest,
      public ::testing::WithParamInterface<
          std::pair<ReportType, SecuritySignalsMode>> {};

TEST_P(ReportUploaderUploadResultSuffixTest, RecordsMetricWithConfigSuffix) {
  const auto [report_type, signals_mode] = GetParam();
  const auto success =
      policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS);
  if (report_type == ReportType::kProfileReport) {
    EXPECT_CALL(client_, UploadChromeProfileReport(use_cookies_, _, _))
        .WillOnce(ScheduleProfileResponse(success));
  } else {
    EXPECT_CALL(client_, UploadReport).WillOnce(ScheduleResponse(success));
  }

  ReportRequestQueue requests;
  requests.push(std::make_unique<ReportRequest>(report_type));
  uploader_->SetRequestAndUpload(
      ReportGenerationConfig(ReportTrigger::kTriggerNone, report_type,
                             signals_mode, use_cookies_),
      std::move(requests), base::DoNothing());
  task_environment_.FastForwardUntilNoTasksRemain();

  histogram_tester_.ExpectUniqueSample(
      base::StrCat({"Enterprise.CloudReporting.ReportUploadResult.",
                    GetReportTypeMetricSuffix(report_type),
                    GetSecuritySignalsModeMetricSuffix(signals_mode)}),
      ReportUploader::ReportStatus::kSuccess, 1);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ReportUploaderUploadResultSuffixTest,
                         ::testing::ValuesIn(kUploadResultSuffixTestParams));

}  // namespace enterprise_reporting
