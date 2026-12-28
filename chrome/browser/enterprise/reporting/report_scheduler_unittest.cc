// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/report_scheduler.h"

#include <array>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/upgrade_detector/build_state.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/device_signals/core/common/signals_features.h"
#include "components/enterprise/browser/controller/fake_browser_dm_token_storage.h"
#include "components/enterprise/browser/reporting/chrome_profile_request_generator.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/enterprise/browser/reporting/prefs.h"
#include "components/enterprise/browser/reporting/report_generation_config.h"
#include "components/enterprise/browser/reporting/report_generator.h"
#include "components/enterprise/browser/reporting/report_request.h"
#include "components/enterprise/browser/reporting/reporting_features.h"
#include "components/enterprise/browser/reporting/security_signals_service.h"
#include "components/enterprise/browser/reporting/user_security_signals_service.h"
#include "components/enterprise/isolated_mode/isolated_mode_features.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/profile_metrics/browser_profile_type.h"
#include "components/reporting/client/report_queue_provider.h"
#include "components/reporting/proto/synced/record_constants.pb.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/version_info/version_info.h"
#include "content/public/test/browser_task_environment.h"
#include "net/cookies/cookie_change_dispatcher.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/reporting/report_scheduler_android.h"
#include "chrome/browser/enterprise/reporting/reporting_delegate_factory_android.h"
#else
#include "chrome/browser/enterprise/reporting/report_scheduler_desktop.h"
#include "chrome/browser/enterprise/reporting/reporting_delegate_factory_desktop.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "components/device_signals/core/browser/mock_signals_aggregator.h"  // nogncheck
#include "components/device_signals/core/browser/signals_aggregator.h"  // nogncheck
#include "components/device_signals/core/browser/signals_types.h"  // nogncheck
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::ByMove;
using ::testing::DoAll;
using ::testing::Invoke;
using ::testing::InvokeWithoutArgs;
using ::testing::Return;
using ::testing::WithArgs;

namespace em = enterprise_management;
namespace enterprise_reporting {

namespace {

constexpr char kDMToken[] = "dm_token";
constexpr char kClientId[] = "client_id";
constexpr base::TimeDelta kUploadFrequency = base::Hours(12);
constexpr base::TimeDelta kNewUploadFrequency = base::Hours(10);

constexpr char kUploadTriggerMetricName[] =
    "Enterprise.CloudReportingUploadTrigger";
constexpr char kSignalsReportingModeMetricName[] =
    "Enterprise.SecurityReport.User.Mode";

#if !BUILDFLAG(IS_CHROMEOS)
// Profile security signals are not supported on ChromeOS.
class TestProfileReportSchedulerDelegate
#if BUILDFLAG(IS_ANDROID)
    : public ReportSchedulerAndroid {
#else
    : public ReportSchedulerDesktop {
#endif  // BUILDFLAG(IS_ANDROID)
 public:
#if BUILDFLAG(IS_ANDROID)
  using Base = ReportSchedulerAndroid;
#else
  using Base = ReportSchedulerDesktop;
#endif  // BUILDFLAG(IS_ANDROID)

  explicit TestProfileReportSchedulerDelegate(Profile* profile)
      : Base(profile) {}

  void NotifyCookieChange(net::CookieChangeCause cause) {
    net::CookieChangeInfo change;
    change.cause = cause;
    user_security_signals_service_->OnCookieChange(change);
  }
};
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace

ACTION_P(ScheduleGeneratorCallback, request_number) {
  ReportRequestQueue requests;
  for (int i = 0; i < request_number; i++)
    requests.push(std::make_unique<ReportRequest>(ReportType::kBrowser));

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(arg0), std::move(requests)));
}

ACTION(ScheduleProfileRequestGeneratorCallback) {
  ReportRequestQueue requests;
  requests.push(std::make_unique<ReportRequest>(ReportType::kProfileReport));

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(arg0), std::move(requests)));
}

// Generates a profile report with security signals that contains
// `certificates_count` certificates.
ACTION_P(ScheduleProfileRequestWithCertificatesGeneratorCallback,
         certificates_count) {
  auto request = std::make_unique<ReportRequest>(ReportType::kProfileReport);
  auto* profile_info = request->GetChromeProfileReportRequest()
                           .mutable_browser_report()
                           ->add_chrome_user_profile_infos();
  profile_info->mutable_profile_signals_report();
  for (int i = 0; i < certificates_count; ++i) {
    profile_info->add_certificates();
  }

  ReportRequestQueue requests;
  requests.push(std::move(request));

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(arg0), std::move(requests)));
}

ACTION(ScheduleProfileRequestGeneratorEmptyReportCallback) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          std::move(arg0),
          base::unexpected(ReportGenerationError::kProfileEmptyReport)));
}

// GMock action that moves the callback at `kArgIndex` into `callbacks`.
template <size_t kArgIndex, typename Callback>
auto CaptureCallback(std::vector<Callback>& callbacks) {
  return ::testing::WithArg<kArgIndex>([&callbacks](auto&& callback) {
    callbacks.push_back(std::move(callback));
  });
}

class MockReportGenerator : public ReportGenerator {
 public:
#if BUILDFLAG(IS_ANDROID)
  explicit MockReportGenerator(
      ReportingDelegateFactoryAndroid* delegate_factory)
      : ReportGenerator(delegate_factory) {}
#else
  explicit MockReportGenerator(
      ReportingDelegateFactoryDesktop* delegate_factory)
      : ReportGenerator(delegate_factory) {}
#endif  // BUILDFLAG(IS_ANDROID)
  void Generate(ReportType report_type, ReportCallback callback) override {
    OnGenerate(report_type, callback);
  }
  MOCK_METHOD(void,
              OnGenerate,
              (ReportType report_type, ReportCallback& callback),
              ());
  MOCK_METHOD(ReportRequestQueue, GenerateBasic, (), ());
};

class MockReportUploader : public ReportUploader {
 public:
  explicit MockReportUploader(int maximum_number_of_retries = 0)
      : ReportUploader(nullptr, maximum_number_of_retries) {}

  MockReportUploader(const MockReportUploader&) = delete;
  MockReportUploader& operator=(const MockReportUploader&) = delete;

  ~MockReportUploader() override = default;
  MOCK_METHOD(void,
              SetRequestAndUpload,
              (const ReportGenerationConfig&,
               ReportRequestQueue,
               ReportCallback),
              (override));
};

class MockChromeProfileRequestGenerator : public ChromeProfileRequestGenerator {
 public:
#if BUILDFLAG(IS_ANDROID)
  explicit MockChromeProfileRequestGenerator(
      ReportingDelegateFactoryAndroid* delegate_factory)
#else
  explicit MockChromeProfileRequestGenerator(
      ReportingDelegateFactoryDesktop* delegate_factory)
#endif  // BUILDFLAG(IS_ANDROID)
      : ChromeProfileRequestGenerator(/*profile_path=*/base::FilePath(),
                                      delegate_factory) {
  }
  void Generate(ReportGenerationConfig generation_config,
                ReportCallback callback) override {
    OnGenerate(callback);
  }
  MOCK_METHOD(void, OnGenerate, (ReportCallback&), ());
};

class ReportSchedulerTest : public ::testing::Test {
 public:
  ReportSchedulerTest(const ReportSchedulerTest&) = delete;
  ReportSchedulerTest& operator=(const ReportSchedulerTest&) = delete;

 protected:
  ReportSchedulerTest() = default;

  ~ReportSchedulerTest() override = default;

  void SetUp() override {
    scoped_feature_list_.InitWithFeatureState(
        kUploadReportOnProfileOpen, upload_report_on_profile_open_enabled());
    ASSERT_TRUE(profile_manager_.SetUp());
    client_ptr_ = std::make_unique<policy::MockCloudPolicyClient>();
    client_ = client_ptr_.get();
    generator_ptr_ =
        std::make_unique<MockReportGenerator>(&report_delegate_factory_);
    generator_ = generator_ptr_.get();
    uploader_ptr_ = std::make_unique<MockReportUploader>();
    uploader_ = uploader_ptr_.get();

    profile_request_generator_ptr_ =
        std::make_unique<MockChromeProfileRequestGenerator>(
            &report_delegate_factory_);
    profile_request_generator_ = profile_request_generator_ptr_.get();

#if !BUILDFLAG(IS_CHROMEOS)
    SetLastUploadVersion(chrome::kChromeVersion);
#endif
    Init(true, kDMToken, kClientId);
  }

  void Init(bool policy_enabled,
            const std::string& dm_token,
            const std::string& client_id) {
    ToggleCloudReport(policy_enabled);
#if !BUILDFLAG(IS_CHROMEOS)
    storage_.SetDMToken(dm_token);
    storage_.SetClientId(client_id);
#endif
  }

  void CreateScheduler() {
    ReportScheduler::CreateParams params;
    params.client = client_;
    params.delegate = report_delegate_factory_.GetReportSchedulerDelegate();
    params.report_generator = std::move(generator_ptr_);
    scheduler_ = std::make_unique<ReportScheduler>(std::move(params));
    scheduler_->QueueReportUploaderForTesting(std::move(uploader_ptr_));
  }

#if !BUILDFLAG(IS_CHROMEOS)
  void CreateSchedulerForProfileReporting(Profile* profile) {
    CreateSchedulerForProfileReporting(
        profile, std::move(profile_request_generator_ptr_));
  }

  void CreateSchedulerForProfileReporting(
      Profile* profile,
      std::unique_ptr<ChromeProfileRequestGenerator> profile_request_generator,
      std::unique_ptr<ReportScheduler::Delegate> delegate = nullptr) {
    ReportScheduler::CreateParams params;
    params.client = client_;
    client_->SetDMToken("dm-token");
    if (delegate) {
      params.delegate = std::move(delegate);
    } else {
      params.delegate =
#if BUILDFLAG(IS_ANDROID)
          std::make_unique<ReportSchedulerAndroid>(profile);
#else
          std::make_unique<ReportSchedulerDesktop>(profile);
#endif  // BUILDFLAG(IS_ANDROID)
    }
    if (params.delegate->GetPrefService()
            ->GetTime(kLastUploadTimestamp)
            .is_null()) {
      SetLastUploadInHour(base::Seconds(0), profile);
    }
    params.profile_request_generator = std::move(profile_request_generator);
    scheduler_ = std::make_unique<ReportScheduler>(std::move(params));
    scheduler_->QueueReportUploaderForTesting(std::move(uploader_ptr_));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  void SetLastUploadInHour(base::TimeDelta gap, Profile* profile = nullptr) {
    previous_set_last_upload_timestamp_ = base::Time::Now() - gap;

    auto* pref_service =
        profile ? profile->GetPrefs()
                : TestingBrowserProcess::GetGlobal()->local_state();
    pref_service->SetTime(kLastUploadTimestamp,
                          previous_set_last_upload_timestamp_);
  }

  void SetReportFrequency(base::TimeDelta frequency,
                          Profile* profile = nullptr) {
    TestingBrowserProcess::GetGlobal()->local_state()->SetTimeDelta(
        kCloudReportingUploadFrequency, frequency);
    if (profile) {
      profile->GetPrefs()->SetTimeDelta(kCloudReportingUploadFrequency,
                                        frequency);
    }
  }

  void ToggleCloudReport(bool enabled) {
    TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetManagedPref(
        kCloudReportingEnabled, std::make_unique<base::Value>(enabled));
  }

#if !BUILDFLAG(IS_CHROMEOS)
  void SetLastUploadVersion(const std::string& version) {
    TestingBrowserProcess::GetGlobal()->local_state()->SetString(
        kLastUploadVersion, version);
  }

  void ExpectLastUploadVersion(const std::string& version) {
    EXPECT_EQ(TestingBrowserProcess::GetGlobal()->local_state()->GetString(
                  kLastUploadVersion),
              version);
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // If lastUploadTimestamp is updated recently, it should be updated as Now().
  // Otherwise, it should be same as previous set timestamp.
  void ExpectLastUploadTimestampUpdated(bool is_updated) {
    auto current_last_upload_timestamp =
        TestingBrowserProcess::GetGlobal()->local_state()->GetTime(
            kLastUploadTimestamp);
    if (is_updated) {
      EXPECT_EQ(base::Time::Now(), current_last_upload_timestamp);
    } else {
      EXPECT_EQ(previous_set_last_upload_timestamp_,
                current_last_upload_timestamp);
    }
  }

  ReportRequestQueue CreateRequests(int number) {
    ReportRequestQueue requests;
    for (int i = 0; i < number; i++)
      requests.push(std::make_unique<ReportRequest>(ReportType::kBrowser));
    return requests;
  }

  // Expects one upload matching `expected_config` and stores its completion
  // callback in `upload_callback`. If `expected_request_count` is set, also
  // asserts the number of uploaded requests.
  void ExpectUploadAndCaptureCallback(
      const ReportGenerationConfig& expected_config,
      ReportUploader::ReportCallback& upload_callback,
      std::optional<size_t> expected_request_count = std::nullopt) {
    EXPECT_CALL(*uploader_, SetRequestAndUpload(expected_config, _, _))
        .WillOnce([&upload_callback, expected_request_count](
                      const ReportGenerationConfig&,
                      ReportRequestQueue requests,
                      ReportUploader::ReportCallback callback) {
          if (expected_request_count) {
            EXPECT_EQ(requests.size(), *expected_request_count);
          }
          upload_callback = std::move(callback);
        });
  }

  // Expects one upload matching `expected_config` and completes it with
  // `status`.
  void ExpectUploadWithStatus(const ReportGenerationConfig& expected_config,
                              ReportUploader::ReportStatus status) {
    EXPECT_CALL(*uploader_, SetRequestAndUpload(expected_config, _, _))
        .WillOnce(RunOnceCallback<2>(status));
  }

  // Chrome OS needn't setup registration.
  void EXPECT_CALL_SetupRegistration() {
#if BUILDFLAG(IS_CHROMEOS)
    EXPECT_CALL(*client_, SetupRegistration(_, _, _)).Times(0);
#else
    EXPECT_CALL(*client_, SetupRegistration(kDMToken, kClientId, _))
        .WillOnce(WithArgs<0>(
            Invoke(client_.get(), &policy::MockCloudPolicyClient::SetDMToken)));
#endif
  }

  // This function is virtual to allow derived classes to override it and test
  // the behavior with the feature enabled/disabled.
  virtual bool upload_report_on_profile_open_enabled() { return false; }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};

#if BUILDFLAG(IS_ANDROID)
  ReportingDelegateFactoryAndroid report_delegate_factory_;
#else
  ReportingDelegateFactoryDesktop report_delegate_factory_;
#endif  // BUILDFLAG(IS_ANDROID)
  std::unique_ptr<policy::MockCloudPolicyClient> client_ptr_;
  std::unique_ptr<MockReportGenerator> generator_ptr_;
  std::unique_ptr<MockReportUploader> uploader_ptr_;
  std::unique_ptr<MockChromeProfileRequestGenerator>
      profile_request_generator_ptr_;
  std::unique_ptr<ReportScheduler> scheduler_;

  raw_ptr<policy::MockCloudPolicyClient> client_ = nullptr;
  raw_ptr<MockReportGenerator> generator_ = nullptr;
  raw_ptr<MockReportUploader, DanglingUntriaged> uploader_ = nullptr;
  raw_ptr<MockChromeProfileRequestGenerator> profile_request_generator_ =
      nullptr;

#if !BUILDFLAG(IS_CHROMEOS)
  policy::FakeBrowserDMTokenStorage storage_;
#endif
  base::Time previous_set_last_upload_timestamp_;
  base::HistogramTester histogram_tester_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ReportSchedulerTest, NoReportWithoutPolicy) {
  Init(false, kDMToken, kClientId);
  CreateScheduler();
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
}

// Chrome OS needn't set dm token and client id in the report scheduler.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ReportSchedulerTest, NoReportWithoutDMToken) {
  Init(true, "", kClientId);
  CreateScheduler();
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
}

TEST_F(ReportSchedulerTest, NoReportWithoutClientId) {
  Init(true, kDMToken, "");
  CreateScheduler();
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
}
#endif

TEST_F(ReportSchedulerTest, UploadReportSucceeded) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Next report is scheduled.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
  ExpectLastUploadTimestampUpdated(true);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}



TEST_F(ReportSchedulerTest, UploadReportTransientError) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kTransientError));

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Next report is scheduled.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
  ExpectLastUploadTimestampUpdated(true);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}

TEST_F(ReportSchedulerTest, UploadReportPersistentError) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kPersistentError));

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Next report is not scheduled.
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
  ExpectLastUploadTimestampUpdated(false);

  // Turn off and on reporting to resume.
  ToggleCloudReport(false);
  ToggleCloudReport(true);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}

TEST_F(ReportSchedulerTest, NoReportGenerate) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(0)));
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Next report is not scheduled.
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
  ExpectLastUploadTimestampUpdated(false);

  // Turn off and on reporting to resume.
  ToggleCloudReport(false);
  ToggleCloudReport(true);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}

TEST_F(ReportSchedulerTest, TimerDelayWithLastUploadTimestamp) {
  const base::TimeDelta gap = base::Hours(10);
  SetLastUploadInHour(gap);
  SetReportFrequency(kUploadFrequency);

  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  base::TimeDelta next_report_delay = kUploadFrequency - gap;
  task_environment_.FastForwardBy(next_report_delay - base::Seconds(1));
  ExpectLastUploadTimestampUpdated(false);
  task_environment_.FastForwardBy(base::Seconds(1));
  ExpectLastUploadTimestampUpdated(true);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}

TEST_F(ReportSchedulerTest, TimerDelayWithoutLastUploadTimestamp) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  ExpectLastUploadTimestampUpdated(false);
  task_environment_.FastForwardBy(base::TimeDelta());
  ExpectLastUploadTimestampUpdated(true);

  ::testing::Mock::VerifyAndClearExpectations(client_);
}

TEST_F(ReportSchedulerTest, TimerDelayUpdate) {
  const base::TimeDelta gap = base::Hours(5);
  SetLastUploadInHour(gap);
  SetReportFrequency(kUploadFrequency);

  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  SetReportFrequency(kNewUploadFrequency);

  // The report should be re-scheduled, moving the time forward with the new
  // interval.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  base::TimeDelta next_report_delay = kNewUploadFrequency - gap;
  task_environment_.FastForwardBy(next_report_delay - base::Seconds(1));
  ExpectLastUploadTimestampUpdated(false);
  task_environment_.FastForwardBy(base::Seconds(1));
  ExpectLastUploadTimestampUpdated(true);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}

TEST_F(ReportSchedulerTest, IgnoreFrequencyWithoutReportEnabled) {
  Init(false, kDMToken, kClientId);
  CreateScheduler();
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  SetReportFrequency(kUploadFrequency);
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  // Toggle reporting on and off.
  EXPECT_CALL_SetupRegistration();
  ToggleCloudReport(true);
  ToggleCloudReport(false);

  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  SetReportFrequency(kNewUploadFrequency);

  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
}

TEST_F(ReportSchedulerTest,
       ReportingIsDisabledWhileNewReportIsScheduledButNotPosted) {
  EXPECT_CALL_SetupRegistration();

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  ToggleCloudReport(false);

  // Next report is not scheduled.
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
  ExpectLastUploadTimestampUpdated(false);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}

TEST_F(ReportSchedulerTest, ReportingIsDisabledWhileNewReportIsPosted) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  ToggleCloudReport(false);

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  ExpectLastUploadTimestampUpdated(true);
  // Next report is not scheduled.
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
}

TEST_F(ReportSchedulerTest,
       ReportingIsDisabledWhileReportGenerationInProgress) {
  EXPECT_CALL_SetupRegistration();
  ReportGenerator::ReportCallback generator_callback;
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce([&generator_callback](
                    ReportType, ReportGenerator::ReportCallback& callback) {
        generator_callback = std::move(callback);
      });
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  CreateScheduler();
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger report generation.
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(generator_callback);

  // Disable reporting while report generation is in progress.
  ToggleCloudReport(false);

  // Next report is not scheduled.
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  // Report generation finishes after reporting is disabled.
  ReportRequestQueue requests;
  requests.push(std::make_unique<ReportRequest>(ReportType::kBrowser));
  std::move(generator_callback).Run(std::move(requests));

  // No report upload should be performed and no crash should occur.
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
  ExpectLastUploadTimestampUpdated(false);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);
}

// Tests that a report whose generation was abandoned when reporting was
// disabled is dropped when it completes after reporting was enabled again and
// the next report started uploading (b:585266806).
TEST_F(ReportSchedulerTest,
       StaleReportFromBeforeStopIsDroppedDuringNextUpload) {
  EXPECT_CALL_SetupRegistration();
  std::vector<ReportGenerator::ReportCallback> generator_callbacks;
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .Times(2)
      .WillRepeatedly(CaptureCallback<1>(generator_callbacks));
  ReportUploader::ReportCallback upload_callback;
  ExpectUploadAndCaptureCallback(
      ReportGenerationConfig(ReportTrigger::kTriggerTimer, ReportType::kBrowser,
                             SecuritySignalsMode::kNoSignals,
                             /*use_cookies=*/false),
      upload_callback, /*expected_request_count=*/2u);

  CreateScheduler();

  // The periodic report starts being generated.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(generator_callbacks.size(), 1u);

  // Reporting is disabled and enabled again while the report is being
  // generated, which starts a new report.
  ToggleCloudReport(false);
  ToggleCloudReport(true);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(generator_callbacks.size(), 2u);

  // The new report is generated first, and its upload starts.
  std::move(generator_callbacks[1]).Run(CreateRequests(2));
  ASSERT_TRUE(upload_callback);

  // The abandoned report completes during the upload, and is dropped.
  std::move(generator_callbacks[0]).Run(CreateRequests(1));
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerTimer);

  // The upload of the new report completes, and the next one is scheduled.
  std::move(upload_callback).Run(ReportUploader::kSuccess);
  ExpectLastUploadTimestampUpdated(true);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(ReportSchedulerTest, ManualReport) {
  SetLastUploadInHour(base::Hours(1));
  EXPECT_CALL_SetupRegistration();

  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerManual,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();

  base::MockOnceClosure callback;
  EXPECT_CALL(callback, Run()).Times(1);
  scheduler_->UploadReport(callback.Get());
  task_environment_.RunUntilIdle();

  ExpectLastUploadTimestampUpdated(true);
  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 6, 1);
  histogram_tester_.ExpectTotalCount(kSignalsReportingModeMetricName, 0);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);
}

TEST_F(ReportSchedulerTest, ScheduledReportAfterManualReport) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerManual,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();

  base::MockOnceClosure callback;
  EXPECT_CALL(callback, Run()).Times(1);

  // Trigger manual report first and then move forward time to trigger timer
  // report.
  scheduler_->UploadReport(callback.Get());
  task_environment_.RunUntilIdle();

  ExpectLastUploadTimestampUpdated(true);
  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 6, 1);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);
}

TEST_F(ReportSchedulerTest, ManualReportWithRegularOneOngoing) {
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));

  // Callback for timer report will be held.
  ReportUploader::ReportCallback saved_timer_callback;
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce([&saved_timer_callback](
                    ReportGenerationConfig config, ReportRequestQueue requests,
                    ReportUploader::ReportCallback callback) {
        saved_timer_callback = std::move(callback);
      });
  CreateScheduler();
  // Trigger timer report first.
  task_environment_.RunUntilIdle();

  base::MockOnceClosure callback;
  EXPECT_CALL(callback, Run()).Times(1);

  // Trigger manual report and then release timer report callback.
  scheduler_->UploadReport(callback.Get());
  std::move(saved_timer_callback).Run(ReportUploader::kSuccess);
  task_environment_.RunUntilIdle();

  ExpectLastUploadTimestampUpdated(true);
  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 1, 1);
  ::testing::Mock::VerifyAndClearExpectations(generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);
}

// Android does not support version updates
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

// Tests that a basic report is generated and uploaded when a browser update is
// detected.
TEST_F(ReportSchedulerTest, OnUpdate) {
  // Pretend that a periodic report was generated recently so that one isn't
  // kicked off during startup.
  SetLastUploadInHour(base::Hours(1));
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowserVersion, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerUpdate,
                                         ReportType::kBrowserVersion,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();
  g_browser_process->GetBuildState()->SetUpdate(
      BuildState::UpdateType::kNormalUpdate,
      base::Version(base::StrCat({"1", version_info::GetVersionNumber()})),
      std::nullopt);
  task_environment_.RunUntilIdle();

  // The timestamp should not have been updated, since a periodic report was not
  // generated/uploaded.
  ExpectLastUploadTimestampUpdated(false);

  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 2, 1);
}

TEST_F(ReportSchedulerTest, OnUpdateAndPersistentError) {
  // Pretend that a periodic report was generated recently so that one isn't
  // kicked off during startup.
  SetLastUploadInHour(base::Hours(1));
  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowserVersion, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerUpdate,
                                         ReportType::kBrowserVersion,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kPersistentError));

  CreateScheduler();
  g_browser_process->GetBuildState()->SetUpdate(
      BuildState::UpdateType::kNormalUpdate,
      base::Version(base::StrCat({"1", version_info::GetVersionNumber()})),
      std::nullopt);
  task_environment_.RunUntilIdle();

  // The timestamp should not have been updated, since a periodic report was not
  // generated/uploaded.
  ExpectLastUploadTimestampUpdated(false);

  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 2, 1);

  // The report should be stopped in case of persistent error.
  g_browser_process->GetBuildState()->SetUpdate(
      BuildState::UpdateType::kNormalUpdate,
      base::Version(base::StrCat({"2", version_info::GetVersionNumber()})),
      std::nullopt);
  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 2, 1);
}

// Tests that a browser report is generated and uploaded following a browser
// version report if the timer fires while the basic report is being uploaded.
TEST_F(ReportSchedulerTest, DeferredTimer) {
  EXPECT_CALL_SetupRegistration();
  CreateScheduler();

  // An update arrives, triggering report generation and upload (sans profiles).
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowserVersion, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));

  // Hang on to the uploader's ReportCallback.
  ReportUploader::ReportCallback saved_callback;
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerUpdate,
                                         ReportType::kBrowserVersion,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce([&saved_callback](ReportGenerationConfig config,
                                  ReportRequestQueue requests,
                                  ReportUploader::ReportCallback callback) {
        saved_callback = std::move(callback);
      });

  g_browser_process->GetBuildState()->SetUpdate(
      BuildState::UpdateType::kNormalUpdate,
      base::Version(base::StrCat({"1", version_info::GetVersionNumber()})),
      std::nullopt);
  task_environment_.RunUntilIdle();
  ::testing::Mock::VerifyAndClearExpectations(generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);

  // Now the timer fires before the upload completes. No new report should be
  // generated yet.
  task_environment_.RunUntilIdle();
  ::testing::Mock::VerifyAndClearExpectations(generator_);

  // Once the previous upload completes, a new report should be generated
  // forthwith.
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  auto new_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*new_uploader,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  std::move(saved_callback).Run(ReportUploader::kSuccess);
  ExpectLastUploadTimestampUpdated(false);
  ::testing::Mock::VerifyAndClearExpectations(generator_);

  this->uploader_ = new_uploader.get();
  this->scheduler_->QueueReportUploaderForTesting(std::move(new_uploader));

  task_environment_.RunUntilIdle();
  ::testing::Mock::VerifyAndClearExpectations(uploader_);
  ExpectLastUploadTimestampUpdated(true);

  histogram_tester_.ExpectBucketCount(kUploadTriggerMetricName, 1, 1);
  histogram_tester_.ExpectBucketCount(kUploadTriggerMetricName, 2, 1);
}

// Tests that a basic report is generated and uploaded during startup when a
// new version is being run and the last periodic upload was less than a day
// ago.
TEST_F(ReportSchedulerTest, OnNewVersion) {
  // Pretend that the last upload was from a different browser version.
  SetLastUploadVersion(chrome::kChromeVersion + std::string("1"));

  // Pretend that a periodic report was generated recently.
  SetLastUploadInHour(base::Hours(1));

  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowserVersion, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerNewVersion,
                                         ReportType::kBrowserVersion,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();

  task_environment_.RunUntilIdle();

  // The timestamp should not have been updated, since a periodic report was not
  // generated/uploaded.
  ExpectLastUploadTimestampUpdated(false);

  // The last upload is now from this version.
  ExpectLastUploadVersion(chrome::kChromeVersion);

  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 3, 1);
}

// Tests that a browser report is generated and uploaded during startup when a
// new version is being run and the last periodic upload was more than a day
// ago.
TEST_F(ReportSchedulerTest, OnNewVersionRegularReport) {
  // Pretend that the last upload was from a different browser version.
  SetLastUploadVersion(chrome::kChromeVersion + std::string("1"));

  // Pretend that a periodic report was last generated over a day ago.
  SetLastUploadInHour(base::Hours(25));

  EXPECT_CALL_SetupRegistration();
  EXPECT_CALL(*generator_, OnGenerate(ReportType::kBrowser, _))
      .WillOnce(WithArgs<1>(ScheduleGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kBrowser,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateScheduler();

  task_environment_.RunUntilIdle();

  // The timestamp should have been updated, since a periodic report was
  // generated/uploaded.
  ExpectLastUploadTimestampUpdated(true);

  // The last upload is now from this version.
  ExpectLastUploadVersion(chrome::kChromeVersion);

  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 1, 1);
}

TEST_F(ReportSchedulerTest, UploadReportSucceededForProfileReporting) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerTimer,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetLastUploadInHour(base::Hours(25), profile);
  CreateSchedulerForProfileReporting(profile);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Next report is scheduled.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
  auto current_last_upload_timestamp =
      profile->GetPrefs()->GetTime(kLastUploadTimestamp);
  EXPECT_EQ(base::Time::Now(), current_last_upload_timestamp);

  // Verify that no security signals mode was recorded, since security signals
  // are disabled.
  histogram_tester_.ExpectTotalCount(kSignalsReportingModeMetricName, 0);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_CHROMEOS)
class UploadReportOnProfileOpenReportSchedulerTest
    : public ReportSchedulerTest {
 protected:
  bool upload_report_on_profile_open_enabled() override { return true; }
};

class EnabledProfileSecuritySignalsReportSchedulerTest
    : public UploadReportOnProfileOpenReportSchedulerTest {
 protected:
  void SetCloudProfileReportingPolicy(TestingProfile* profile, bool enabled) {
    profile->GetTestingPrefService()->SetManagedPref(
        kCloudProfileReportingEnabled, base::Value(enabled));
  }

  void SetUserSecuritySignalsPolicy(
      TestingProfile* profile,
      bool enabled,
      std::optional<bool> use_cookies = std::nullopt) {
    profile->GetTestingPrefService()->SetManagedPref(
        kUserSecuritySignalsReporting, base::Value(enabled));
    if (use_cookies) {
      profile->GetTestingPrefService()->SetManagedPref(
          kUserSecurityAuthenticatedReporting, base::Value(*use_cookies));
    }
  }

  // Creates a profile for which only security signals reporting is enabled.
  TestingProfile* CreateSignalsOnlyProfile() {
    TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
    SetCloudProfileReportingPolicy(profile, false);
    SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
    return profile;
  }

  // Creates a profile for which status reporting and security signals
  // reporting are enabled.
  TestingProfile* CreateStatusAndSignalsProfile(
      TestingProfile::TestingFactories factories = {}) {
    TestingProfile* profile =
        profile_manager_.CreateTestingProfile("profile", std::move(factories));
    SetCloudProfileReportingPolicy(profile, true);
    SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
    return profile;
  }

  // Creates a profile for which only security signals reporting is enabled,
  // and a scheduler for it.
  void CreateSchedulerForSignalsOnlyProfile() {
    CreateSchedulerForProfileReporting(CreateSignalsOnlyProfile());
  }

  // Configures a client certificate selector policy on `profile` so report
  // generation fetches a device attestation challenge, and returns the list.
  base::ListValue SetClientCertificatesSelectorsPolicy(
      TestingProfile* profile,
      std::string_view issuer_cn = "IssuerCN") {
    base::ListValue cert_selectors;
    base::DictValue selector;
    base::DictValue issuer;
    issuer.Set("CN", issuer_cn);
    selector.Set("ISSUER", std::move(issuer));
    cert_selectors.Append(std::move(selector));
    profile->GetTestingPrefService()->SetManagedPref(
        kSecuritySignalsClientCertificatesSelectors,
        base::Value(cert_selectors.Clone()));
    return cert_selectors;
  }

  // Starts the profile-opened report, then disables status reporting while it
  // is in flight and verifies a replacement report starts immediately.
  template <typename Callback>
  void StartReportThenDisableStatusReporting(
      TestingProfile* profile,
      const std::vector<Callback>& callbacks) {
    task_environment_.FastForwardBy(base::TimeDelta());
    ASSERT_EQ(callbacks.size(), 1u);

    SetCloudProfileReportingPolicy(profile, false);
    ASSERT_EQ(callbacks.size(), 2u);
  }

  static em::GenerateChromeProfileChallengeResponse CreateChallengeResponse(
      const std::string& challenge) {
    em::GenerateChromeProfileChallengeResponse response;
    response.set_challenge(challenge);
    return response;
  }

  // Returns the "certificates_count" of the last uploaded signals, or
  // std::nullopt if there are none.
  std::optional<int> GetLastUploadedCertificatesCount() {
    const std::optional<base::DictValue>& signals =
        scheduler_->GetLastUploadedSignals();
    return signals ? signals->FindInt("certificates_count") : std::nullopt;
  }

  // Returns a profile report with security signals that contains
  // `certificates_count` certificates.
  static ReportRequestQueue CreateProfileRequestWithCertificates(
      int certificates_count) {
    auto request = std::make_unique<ReportRequest>(ReportType::kProfileReport);
    auto* profile_info = request->GetChromeProfileReportRequest()
                             .mutable_browser_report()
                             ->add_chrome_user_profile_infos();
    profile_info->mutable_profile_signals_report();
    for (int i = 0; i < certificates_count; ++i) {
      profile_info->add_certificates();
    }

    ReportRequestQueue requests;
    requests.push(std::move(request));
    return requests;
  }

  // Returns the config expected for a profile report.
  static ReportGenerationConfig ProfileReportConfig(
      ReportTrigger trigger,
      SecuritySignalsMode security_signals_mode,
      bool use_cookies = false,
      std::optional<std::string> challenge = std::nullopt,
      base::ListValue cert_selectors = {},
      bool is_retrying = false) {
    return ReportGenerationConfig(
        trigger, ReportType::kProfileReport, security_signals_mode, use_cookies,
        std::move(challenge), std::move(cert_selectors), is_retrying);
  }

  // Returns the config expected for a signals-only profile report.
  static ReportGenerationConfig SignalsOnlyConfig(
      ReportTrigger trigger,
      std::optional<std::string> challenge = std::nullopt,
      base::ListValue cert_selectors = {},
      bool is_retrying = false,
      bool use_cookies = false) {
    return ProfileReportConfig(trigger, SecuritySignalsMode::kSignalsOnly,
                               use_cookies, std::move(challenge),
                               std::move(cert_selectors), is_retrying);
  }

  void SetUploaderWithRetries(int maximum_number_of_retries) {
    auto uploader =
        std::make_unique<MockReportUploader>(maximum_number_of_retries);
    uploader_ = nullptr;
    uploader_ptr_ = std::move(uploader);
    uploader_ = uploader_ptr_.get();
  }

  void FailChallengeAndWaitForRetry(
      policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback&
          challenge_callback,
      policy::DeviceManagementStatus status,
      base::TimeDelta backoff_bound) {
    ASSERT_TRUE(challenge_callback);
    // Leaves `challenge_callback` null for the next fetch to refill.
    std::exchange(challenge_callback, {})
        .Run(status, em::GenerateChromeProfileChallengeResponse());
    EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
              ReportTrigger::kTriggerProfileOpened);
    task_environment_.FastForwardBy(base::Minutes(1));
    EXPECT_FALSE(challenge_callback);
    task_environment_.FastForwardBy(backoff_bound - base::Minutes(1));
  }

  MockReportUploader& QueueUploader() {
    auto uploader = std::make_unique<MockReportUploader>();
    MockReportUploader& uploader_ref = *uploader;
    scheduler_->QueueReportUploaderForTesting(std::move(uploader));
    return uploader_ref;
  }

  void ExpectProfileGenerations(int count) {
    EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
        .Times(count)
        .WillRepeatedly(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  }

  void ExpectFollowUpUpload(ReportGenerationConfig config) {
    MockReportUploader& second_uploader = QueueUploader();
    EXPECT_CALL(second_uploader, SetRequestAndUpload(std::move(config), _, _))
        .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  }

  void StartInFlightReport(TestingProfile* profile,
                           ReportGenerationConfig config,
                           int expected_generations,
                           ReportUploader::ReportCallback& upload_callback) {
    ExpectProfileGenerations(expected_generations);
    ExpectUploadAndCaptureCallback(std::move(config), upload_callback);
    CreateSchedulerForProfileReporting(profile);
    task_environment_.FastForwardBy(base::TimeDelta());
    ASSERT_TRUE(upload_callback);
  }

  void FinishUploadAndExpectIdle(
      ReportUploader::ReportCallback upload_callback,
      ReportUploader::ReportStatus status = ReportUploader::kSuccess) {
    std::move(upload_callback).Run(status);
    task_environment_.FastForwardBy(base::TimeDelta());
    EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
              ReportTrigger::kTriggerNone);
  }

  void ExpectChallengeSuccess(
      std::initializer_list<std::string_view> challenges) {
    auto& expectation =
        EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_));
    for (std::string_view challenge : challenges) {
      expectation.WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_SUCCESS,
                             CreateChallengeResponse(std::string(challenge))));
    }
  }

  void StartInFlightChallengeFetch(
      TestingProfile* profile,
      int expected_generations,
      policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback&
          challenge_callback,
      std::optional<std::string_view> follow_up_challenge = std::nullopt) {
    auto& expectation = EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
                            .WillOnce(MoveArg<0>(&challenge_callback));
    if (follow_up_challenge) {
      expectation.WillOnce(RunOnceCallback<0>(
          policy::DM_STATUS_SUCCESS,
          CreateChallengeResponse(std::string(*follow_up_challenge))));
    }
    ExpectProfileGenerations(expected_generations);
    CreateSchedulerForProfileReporting(profile);
    task_environment_.FastForwardBy(base::TimeDelta());
    ASSERT_TRUE(challenge_callback);
  }

  void InsertCookieAndFlush(TestProfileReportSchedulerDelegate& delegate) {
    delegate.NotifyCookieChange(net::CookieChangeCause::INSERTED);
    // Flush the posted `kCookieChange` task so `kTriggerSecurity` is queued.
    task_environment_.FastForwardBy(base::TimeDelta());
  }

  void ExpectSecurityTriggerKeptWhenSelectorsChangedDuringUnusableChallenge(
      policy::DeviceManagementStatus status,
      std::optional<std::string_view> response_challenge) {
    TestingProfile* profile = CreateSignalsOnlyProfile();
    SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
    policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
        challenge_callback;
    ASSERT_NO_FATAL_FAILURE(StartInFlightChallengeFetch(
        profile, /*expected_generations=*/2, challenge_callback,
        /*follow_up_challenge=*/"challenge_b"));

    base::ListValue selectors_b =
        SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
    TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

    std::optional<std::string> expected_challenge =
        response_challenge
            ? std::make_optional(std::string(*response_challenge))
            : std::nullopt;
    ExpectUploadWithStatus(
        SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened,
                          std::move(expected_challenge), selectors_b.Clone()),
        ReportUploader::kSuccess);
    ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                           "challenge_b", selectors_b.Clone()));
    std::move(challenge_callback)
        .Run(status,
             response_challenge
                 ? CreateChallengeResponse(std::string(*response_challenge))
                 : em::GenerateChromeProfileChallengeResponse());
    task_environment_.FastForwardBy(base::TimeDelta());
    EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
              ReportTrigger::kTriggerNone);
  }

  void ExpectSecurityTriggerDroppedWhenSelectorsClearedDuringChallengeFetch(
      policy::DeviceManagementStatus status,
      std::optional<std::string_view> response_challenge) {
    TestingProfile* profile = CreateSignalsOnlyProfile();
    SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
    policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
        challenge_callback;
    ASSERT_NO_FATAL_FAILURE(StartInFlightChallengeFetch(
        profile, /*expected_generations=*/1, challenge_callback));

    profile->GetTestingPrefService()->RemoveManagedPref(
        kSecuritySignalsClientCertificatesSelectors);
    TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

    ExpectUploadWithStatus(
        SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened),
        ReportUploader::kSuccess);
    std::move(challenge_callback)
        .Run(status,
             response_challenge
                 ? CreateChallengeResponse(std::string(*response_challenge))
                 : em::GenerateChromeProfileChallengeResponse());
    task_environment_.FastForwardBy(base::TimeDelta());
    EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
              ReportTrigger::kTriggerNone);
  }

  void ExpectSecurityTriggerDroppedOnUploadError(
      ReportUploader::ReportStatus status) {
    TestingProfile* profile = CreateSignalsOnlyProfile();
    base::ListValue selectors_a =
        SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
    ExpectChallengeSuccess({"challenge_a"});
    ReportUploader::ReportCallback upload_callback;
    ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
        profile,
        SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_a",
                          selectors_a.Clone()),
        /*expected_generations=*/1, upload_callback));

    SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
    TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

    FinishUploadAndExpectIdle(std::move(upload_callback), status);
  }

  TestProfileReportSchedulerDelegate& CreateSchedulerForProfileWithTestDelegate(
      TestingProfile* profile) {
    auto delegate =
        std::make_unique<TestProfileReportSchedulerDelegate>(profile);
    TestProfileReportSchedulerDelegate& delegate_ref = *delegate;
    CreateSchedulerForProfileReporting(
        profile, std::move(profile_request_generator_ptr_),
        std::move(delegate));
    return delegate_ref;
  }

  // Triggers a security signals report, as the user security signals service
  // does periodically or on events.
  void TriggerSecurityReport(
      SecurityReportTrigger trigger = SecurityReportTrigger::kTimer) {
    auto* delegate = scheduler_->GetDelegateForTesting();
#if BUILDFLAG(IS_ANDROID)
    static_cast<ReportSchedulerAndroid*>(delegate)->OnReportEventTriggered(
        trigger);
#else
    static_cast<ReportSchedulerDesktop*>(delegate)->OnReportEventTriggered(
        trigger);
#endif  // BUILDFLAG(IS_ANDROID)
  }
};

// Profile reporting does not support ChromeOS.
TEST_F(UploadReportOnProfileOpenReportSchedulerTest,
       UploadReportSucceededForProfileReporting) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerProfileOpened,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, base::Value(true));
  CreateSchedulerForProfileReporting(profile);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Next report is scheduled.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
  auto current_last_upload_timestamp =
      profile->GetPrefs()->GetTime(kLastUploadTimestamp);
  EXPECT_EQ(base::Time::Now(), current_last_upload_timestamp);

  // Verify that no security signals mode was recorded, since security signals
  // are disabled.
  histogram_tester_.ExpectTotalCount(kSignalsReportingModeMetricName, 0);

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);
}

// Tests that cookies will be used as part of the upload when both the security
// signals policy is disabled but kUserSecurityAuthenticatedReporting is
// enabled.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ProfileReportingDisabled_UserSecuritySignalsPolicyEnabled_WithCookies) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerProfileOpened,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kSignalsOnly,
                                         /*use_cookies=*/true),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(profile, false);
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true, /*use_cookies=*/true);
  CreateSchedulerForProfileReporting(profile);

  // Fast forward to let the startup report complete.
  task_environment_.FastForwardBy(base::TimeDelta());

  histogram_tester_.ExpectUniqueSample(kSignalsReportingModeMetricName, 2, 1);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ProfileReportingDisabledWhileReportGenerationInProgress) {
  ReportGenerator::ReportCallback generator_callback;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(
          [&generator_callback](ReportGenerator::ReportCallback& callback) {
            generator_callback = std::move(callback);
          });
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(profile, true);
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  CreateSchedulerForProfileReporting(profile);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Fast forward to trigger the startup report generation.
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(generator_callback);

  // Disable profile reporting while generation is in progress.
  SetCloudProfileReportingPolicy(profile, false);
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  // Report generation finishes after reporting is disabled.
  ReportRequestQueue requests;
  requests.push(std::make_unique<ReportRequest>(ReportType::kProfileReport));
  std::move(generator_callback).Run(std::move(requests));

  // No upload should be performed and no crash should occur.
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);
}

// Edge case where:
// - Security signals reporting is disabled, but reporting is turned on
// - Before status report finishes, security signals reporting is enabled, so a
// signals-only report is scheduled
// - We need to make sure that the first report does not affect signals
// reporting timer/trigger, and the signals-only report is generated/uploaded
// afterwards
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SignalsReportingRaceConditionPrevented) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .Times(2)
      .WillRepeatedly(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerProfileOpened,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce([&](const ReportGenerationConfig&, ReportRequestQueue,
                    ReportUploader::ReportCallback callback) {
        // Trigger a signals-only report before the no-signals status report
        // finishes generating. This trigger will be added to pending triggers.
        SetUserSecuritySignalsPolicy(profile, /*enabled=*/true,
                                     /*use_cookies=*/true);
        std::move(callback).Run(ReportUploader::kSuccess);
      });

  SetCloudProfileReportingPolicy(profile, true);

  auto second_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*second_uploader,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerSecurity,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kSignalsOnly,
                                         /*use_cookies=*/true),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  scheduler_->QueueReportUploaderForTesting(std::move(second_uploader));

  // Trigger a status report without signals, which will then trigger a
  // signals-only report before it finishes.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());
}

// Tests the use-case where a report is being requested manually when profile
// reporting is not enabled, but security signals are.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       UploadManualReportSucceededForProfileReporting_OnlySecurity) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .Times(::testing::AtLeast(2))
      .WillRepeatedly(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerSecurity,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kSignalsOnly,
                                         /*use_cookies=*/true),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(profile, false);
  CreateSchedulerForProfileReporting(profile);

  // Fast forward to let the startup report complete.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Queue uploader for the security signals report.
  auto uploader_security = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*uploader_security,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerSecurity,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kSignalsOnly,
                                         /*use_cookies=*/true),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  scheduler_->QueueReportUploaderForTesting(std::move(uploader_security));

  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true, /*use_cookies=*/true);
  task_environment_.FastForwardBy(base::TimeDelta());

  scheduler_->UploadReport(base::DoNothing());
  task_environment_.FastForwardBy(base::TimeDelta());

  // All 2 reports are signals-only (kSignalsOnly).
  histogram_tester_.ExpectBucketCount(kSignalsReportingModeMetricName, 2, 2);
}

// Tests the use-case where a report is being requested manually when neither
// profile reporting nor security signals are enabled.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       UploadManualReportForProfileReporting_PoliciesDisabled) {
  // First set of expectations is for the timed security upload.
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(profile, false);
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);

  CreateSchedulerForProfileReporting(profile);
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  scheduler_->UploadReport(base::DoNothing());
  task_environment_.FastForwardBy(base::TimeDelta());

  histogram_tester_.ExpectTotalCount(kSignalsReportingModeMetricName, 0);
}

// Tests that no cookies will be used as part of the upload when the security
// signals policy is disabled.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ProfileReportingEnabled_UserSecuritySignalsPolicyDisabled) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerProfileOpened,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  SetCloudProfileReportingPolicy(profile, true);
  CreateSchedulerForProfileReporting(profile);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Verify that the timer is restarted.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
  histogram_tester_.ExpectTotalCount(kSignalsReportingModeMetricName, 0);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       StartupReportTriggerFlagResetOnCompletion) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerProfileOpened,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  SetCloudProfileReportingPolicy(profile, true);

  CreateSchedulerForProfileReporting(profile);

  // Wait for startup report to complete.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Flip-flop the preference.
  SetCloudProfileReportingPolicy(profile, false);
  SetCloudProfileReportingPolicy(profile, true);

  // Verify that timer is started.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
}

// Tests the use-case where a report is being requested manually when profile
// reporting is enabled but not security signals.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       UploadManualReportSucceededForProfileReporting_NoSecurity) {
  // First expect the automatic startup report.
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .Times(2)
      .WillRepeatedly(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerProfileOpened,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  SetCloudProfileReportingPolicy(profile, true);

  SetLastUploadInHour(base::Hours(1), profile);

  CreateSchedulerForProfileReporting(profile);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Fast forward to let the startup report complete.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Now expect the manual report.
  auto second_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*second_uploader,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerManual,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kNoSignals,
                                         /*use_cookies=*/false),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  scheduler_->QueueReportUploaderForTesting(std::move(second_uploader));

  scheduler_->UploadReport(base::DoNothing());
  task_environment_.FastForwardBy(base::TimeDelta());

  histogram_tester_.ExpectTotalCount(kSignalsReportingModeMetricName, 0);
}

// Tests the use-case where a report is being requested manually when both
// profile reporting and security signals are enabled.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       UploadManualReportSucceededForProfileReporting_Both) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .Times(::testing::AtLeast(2))
      .WillRepeatedly(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  EXPECT_CALL(*uploader_, SetRequestAndUpload(
                              ReportGenerationConfig(
                                  ReportTrigger::kTriggerProfileOpened,
                                  ReportType::kProfileReport,
                                  SecuritySignalsMode::kSignalsAttached, true),
                              _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(profile, true);
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true, /*use_cookies=*/true);
  SetLastUploadInHour(base::Hours(1), profile);

  CreateSchedulerForProfileReporting(profile);

  // Queue uploader for the security signals report.
  auto uploader_manual = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*uploader_manual,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerManual,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kSignalsAttached,
                                         /*use_cookies=*/true),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  scheduler_->QueueReportUploaderForTesting(std::move(uploader_manual));

  task_environment_.FastForwardBy(base::TimeDelta());

  scheduler_->UploadReport(base::DoNothing());
  task_environment_.FastForwardBy(base::TimeDelta());

  // 2 status reports with signals (kTriggerProfileOpened and kTriggerManual).
  histogram_tester_.ExpectBucketCount(kSignalsReportingModeMetricName, 1, 2);
  histogram_tester_.ExpectBucketCount(kSignalsReportingModeMetricName, 2, 0);
}

// Tests that an error during base profile report generation (e.g.,
// the profile was not fully loaded yet) resets the timer for the next cycle.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       UploadReportTransientError_ProfileEmpty) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(
          WithArgs<0>(ScheduleProfileRequestGeneratorEmptyReportCallback()));
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  SetCloudProfileReportingPolicy(profile, true);

  SetLastUploadInHour(base::Hours(25), profile);

  CreateSchedulerForProfileReporting(profile);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
  auto current_last_upload_timestamp =
      profile->GetPrefs()->GetTime(kLastUploadTimestamp);
  EXPECT_EQ(base::Time::Now(), current_last_upload_timestamp);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.CloudReportingReportGenerationError",
      ReportGenerationError::kProfileEmptyReport, 1);
  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);
}

// Verify that a security report trigger is aborted and not active if security
// signals reporting is disabled.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerGatedWhenSignalsReportingDisabled) {
  // Expect no generation or upload calls.
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_)).Times(0);
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  SetCloudProfileReportingPolicy(profile, false);

  CreateSchedulerForProfileReporting(profile);

  TriggerSecurityReport();

  EXPECT_NE(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerSecurity);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ChallengeFetchedWhenPolicySet) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  // Enable reporting and security signals
  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);

  // Set certificates selectors policy to non-empty
  base::ListValue policy_value;
  base::DictValue selector;
  base::DictValue issuer;
  issuer.Set("CN", "IssuerCN");
  selector.Set("ISSUER", std::move(issuer));
  policy_value.Append(std::move(selector));
  profile->GetTestingPrefService()->SetManagedPref(
      kSecuritySignalsClientCertificatesSelectors,
      base::Value(policy_value.Clone()));

  // Expect challenge fetch
  em::GenerateChromeProfileChallengeResponse challenge_response;
  challenge_response.set_challenge("test_challenge");

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_SUCCESS, challenge_response));

  // Expect report generation and upload with the challenge
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, "test_challenge", policy_value.Clone()),
          _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger report.
  task_environment_.FastForwardBy(base::TimeDelta());
}

// Tests that a selectors policy without any usable selector does not fetch a
// challenge, since no certificate would be collected. This covers entries that
// aren't dictionaries and dictionaries without a non-empty ISSUER or SUBJECT
// value, such as ones with unknown keys, empty values or non-string values.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ChallengeNotFetchedWithoutUsableSelector) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);

  base::ListValue policy_value = base::test::ParseJsonList(R"([
      "IssuerCN",
      1,
      null,
      {"issuer": {"cn": "IssuerCN"}},
      {"ISSUER": {"CN": ""}},
      {"ISSUER": {}},
      {"SUBJECT": {"CN": 123}},
      {"pattern": "https://www.example.com",
       "filter": {"ISSUER": {"CN": "IssuerCN"}}}
  ])");
  profile->GetTestingPrefService()->SetManagedPref(
      kSecuritySignalsClientCertificatesSelectors,
      base::Value(policy_value.Clone()));

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_)).Times(0);

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, std::nullopt, policy_value.Clone()),
          _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger report.
  task_environment_.FastForwardBy(base::TimeDelta());
}

// Tests that an empty dictionary selector fetches a challenge, since it
// matches all certificates like an empty AutoSelectCertificateForUrls filter.
// The other entries of the list are skipped.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ChallengeFetchedForEmptyDictionarySelector) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);

  base::ListValue policy_value =
      base::test::ParseJsonList(R"(["IssuerCN", {"ISSUER": {"CN": ""}}, {}])");
  profile->GetTestingPrefService()->SetManagedPref(
      kSecuritySignalsClientCertificatesSelectors,
      base::Value(policy_value.Clone()));

  em::GenerateChromeProfileChallengeResponse challenge_response;
  challenge_response.set_challenge("test_challenge");
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_SUCCESS, challenge_response));

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, "test_challenge", policy_value.Clone()),
          _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger report.
  task_environment_.FastForwardBy(base::TimeDelta());
}

// Tests that the challenge is dropped if the selectors are cleared while it is
// being fetched, since no certificate is collected without a selector.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SelectorsClearedWhileChallengeIsFetched) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);
  profile->GetTestingPrefService()->SetManagedPref(
      kSecuritySignalsClientCertificatesSelectors,
      base::Value(
          base::test::ParseJsonList(R"([{"ISSUER": {"CN": "IssuerCN"}}])")));

  // Hold the challenge response until the policy is cleared.
  policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
      challenge_callback;
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(MoveArg<0>(&challenge_callback));

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(
                      expected_trigger, ReportType::kProfileReport,
                      expected_mode, /*use_cookies=*/false,
                      /*challenge=*/std::nullopt,
                      /*client_certificates_selectors=*/base::ListValue()),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger report and start the challenge fetch.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_FALSE(challenge_callback.is_null());

  profile->GetTestingPrefService()->RemoveManagedPref(
      kSecuritySignalsClientCertificatesSelectors);

  em::GenerateChromeProfileChallengeResponse challenge_response;
  challenge_response.set_challenge("test_challenge");
  std::move(challenge_callback)
      .Run(policy::DM_STATUS_SUCCESS, challenge_response);
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ChallengeNotFetchedWhenPolicyNotSet) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  // Enable reporting and security signals
  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);

  // Policy kSecuritySignalsClientCertificatesSelectors is NOT set.

  // Expect NO challenge fetch
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_)).Times(0);

  // Expect report generation and upload with EMPTY challenge
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(ReportGenerationConfig(
                                      expected_trigger,
                                      ReportType::kProfileReport, expected_mode,
                                      /*use_cookies=*/false, std::nullopt),
                                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger report.
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       ReportGenerationProceedsWhenChallengeFetchFailsNonTransiently) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  // Enable reporting and security signals
  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);

  // Set certificates selectors policy to non-empty
  base::ListValue policy_value;
  base::DictValue selector;
  base::DictValue issuer;
  issuer.Set("CN", "IssuerCN");
  selector.Set("ISSUER", std::move(issuer));
  policy_value.Append(std::move(selector));
  profile->GetTestingPrefService()->SetManagedPref(
      kSecuritySignalsClientCertificatesSelectors,
      base::Value(policy_value.Clone()));

  // Non-transient failures (e.g. HTTP 400 when attestation is disabled on the
  // server) still proceed without a challenge.
  em::GenerateChromeProfileChallengeResponse challenge_response;
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(RunOnceCallback<0>(policy::DM_STATUS_REQUEST_INVALID,
                                   challenge_response));

  // Expect report generation and upload with EMPTY challenge
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, std::nullopt, policy_value.Clone()),
          _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger report.
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TransientChallengeFetchFailureRetriesWithBackoffThenUploads) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  SetUploaderWithRetries(/*maximum_number_of_retries=*/3);

  policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
      challenge_callback;
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .Times(4)
      .WillRepeatedly(MoveArg<0>(&challenge_callback));
  ExpectProfileGenerations(1);
  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_4",
                        selectors.Clone(), /*is_retrying=*/true),
      ReportUploader::kSuccess);

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  // Each transient error schedules a non-zero backoff retry without uploading.
  constexpr auto kTransientAttempts =
      std::to_array<std::pair<policy::DeviceManagementStatus, base::TimeDelta>>(
          {
              {policy::DM_STATUS_REQUEST_FAILED, base::Minutes(3)},
              {policy::DM_STATUS_TEMPORARY_UNAVAILABLE, base::Minutes(5)},
              {policy::DM_STATUS_SERVICE_TOO_MANY_REQUESTS, base::Minutes(9)},
          });
  for (const auto& [status, backoff_bound] : kTransientAttempts) {
    ASSERT_NO_FATAL_FAILURE(FailChallengeAndWaitForRetry(
        challenge_callback, status, backoff_bound));
  }

  ASSERT_TRUE(challenge_callback);
  std::move(challenge_callback)
      .Run(policy::DM_STATUS_SUCCESS, CreateChallengeResponse("challenge_4"));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
  EXPECT_FALSE(profile->GetPrefs()
                   ->GetTime(kLastSignalsUploadAttemptTimestamp)
                   .is_null());
  // The upload trigger is recorded once (8 = kProfileOpened), for the upload
  // after the retries.
  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 8, 1);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TransientChallengeFetchFailureRetriesUpToLimitWithoutUploading) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  SetUploaderWithRetries(/*maximum_number_of_retries=*/3);

  // The initial fetch and all 3 retries fail transiently.
  policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
      challenge_callback;
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .Times(4)
      .WillRepeatedly(MoveArg<0>(&challenge_callback));
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_)).Times(0);
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  // Each of the first 3 failures schedules a retry after a 2, 4, then 8 minute
  // backoff (minus up to 10% jitter) that fetches a new challenge.
  constexpr auto kBackoffBounds = std::to_array<base::TimeDelta>(
      {base::Minutes(3), base::Minutes(5), base::Minutes(9)});
  for (base::TimeDelta backoff_bound : kBackoffBounds) {
    ASSERT_NO_FATAL_FAILURE(FailChallengeAndWaitForRetry(
        challenge_callback, policy::DM_STATUS_TEMPORARY_UNAVAILABLE,
        backoff_bound));
  }

  // The 4th failure exceeds the retry limit and ends the cycle without
  // generating or uploading a report.
  ASSERT_TRUE(challenge_callback);
  std::exchange(challenge_callback, {})
      .Run(policy::DM_STATUS_TEMPORARY_UNAVAILABLE,
           em::GenerateChromeProfileChallengeResponse());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);

  // No 5th fetch happens, even after the next 16 minute backoff would have
  // elapsed.
  task_environment_.FastForwardBy(base::Minutes(20));
  EXPECT_FALSE(challenge_callback);
  EXPECT_TRUE(profile->GetPrefs()
                  ->GetTime(kLastSignalsUploadAttemptTimestamp)
                  .is_null());
  // No upload was attempted in the cycle, so no upload result is recorded.
  histogram_tester_.ExpectTotalCount(
      "Enterprise.CloudReporting.ReportUploadResult.ProfileSignalsOnly", 0);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TransientChallengeFetchFailureAfterUploadRetryDoesNotUploadCertless) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  // MockReportUploader::SetRequestAndUpload does not increment the uploader's
  // failure count; shared retry budget is verified in ReportUploaderTest.
  SetUploaderWithRetries(/*maximum_number_of_retries=*/1);

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(RunOnceCallback<0>(policy::DM_STATUS_SUCCESS,
                                   CreateChallengeResponse("challenge_1")))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_TEMPORARY_UNAVAILABLE,
                             em::GenerateChromeProfileChallengeResponse()))
      .WillOnce(RunOnceCallback<0>(policy::DM_STATUS_SUCCESS,
                                   CreateChallengeResponse("challenge_3")));
  ExpectProfileGenerations(2);
  ReportGenerationConfig initial_config = SignalsOnlyConfig(
      ReportTrigger::kTriggerProfileOpened, "challenge_1", selectors.Clone());
  EXPECT_CALL(*uploader_, SetRequestAndUpload(initial_config, _, _));

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  // Simulate an upload retry hitting a transient challenge outage.
  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_3",
                        selectors.Clone(), /*is_retrying=*/true),
      ReportUploader::kSuccess);
  uploader_->NotifyReportWillRetry(initial_config);
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerProfileOpened);

  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
  // Both uploads belong to one cycle, so the upload trigger is recorded once
  // (8 = kProfileOpened).
  histogram_tester_.ExpectUniqueSample(kUploadTriggerMetricName, 8, 1);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TransientChallengeFetchFailureAfterUploadRecordsUploadResult) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  // With no retries left, a challenge failure on the upload retry exhausts the
  // budget immediately.
  SetUploaderWithRetries(/*maximum_number_of_retries=*/0);

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(RunOnceCallback<0>(policy::DM_STATUS_SUCCESS,
                                   CreateChallengeResponse("challenge_1")))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_TEMPORARY_UNAVAILABLE,
                             em::GenerateChromeProfileChallengeResponse()));
  ExpectProfileGenerations(1);
  ReportGenerationConfig initial_config = SignalsOnlyConfig(
      ReportTrigger::kTriggerProfileOpened, "challenge_1", selectors.Clone());
  EXPECT_CALL(*uploader_, SetRequestAndUpload(initial_config, _, _));

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  // The cycle already sent an upload, so running out of retries on the
  // challenge failure records the upload result.
  uploader_->NotifyReportWillRetry(initial_config);
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.CloudReporting.ReportUploadResult.ProfileSignalsOnly",
      ReportUploader::ReportStatus::kTransientError, 1);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TransientChallengeFetchFailureCancelledWhenSecuritySignalsDisabled) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  SetUploaderWithRetries(/*maximum_number_of_retries=*/2);

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_TEMPORARY_UNAVAILABLE,
                             em::GenerateChromeProfileChallengeResponse()));
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_)).Times(0);
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerProfileOpened);

  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(
    EnabledProfileSecuritySignalsReportSchedulerTest,
    TransientChallengeFetchFailureSkipsChallengeIfSelectorsClearedInBackoff) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  SetUploaderWithRetries(/*maximum_number_of_retries=*/2);

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_TEMPORARY_UNAVAILABLE,
                             em::GenerateChromeProfileChallengeResponse()));
  ExpectProfileGenerations(1);
  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt, {},
                        /*is_retrying=*/true),
      ReportUploader::kSuccess);

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerProfileOpened);

  profile->GetTestingPrefService()->RemoveManagedPref(
      kSecuritySignalsClientCertificatesSelectors);
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       NoChallengeFetchedWhenCertificateCollectionDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      enterprise_signals::features::kCertificateCollectionEnabled);
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");

  // No certificates can be collected, so no challenge is fetched and a
  // challenge outage cannot hold the report back.
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_)).Times(0);
  ExpectProfileGenerations(1);
  ExpectUploadWithStatus(SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened,
                                           std::nullopt, selectors.Clone()),
                         ReportUploader::kSuccess);

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedForSelectorChangeWithoutCertificateCollection) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      enterprise_signals::features::kCertificateCollectionEnabled);
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_)).Times(0);
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile,
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt,
                        selectors_a.Clone()),
      /*expected_generations=*/1, upload_callback));

  // Without certificate collection, a selector change cannot change the
  // report, so it does not need a follow-up.
  SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TransientErrorWithCertificates_TriggersBackoffRetry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      enterprise_signals::features::kCertificateCollectionEnabled);

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);

  // Set certificates selectors policy to non-empty
  base::ListValue policy_value;
  base::DictValue selector;
  base::DictValue issuer;
  issuer.Set("CN", "IssuerCN");
  selector.Set("ISSUER", std::move(issuer));
  policy_value.Append(std::move(selector));
  profile->GetTestingPrefService()->SetManagedPref(
      kSecuritySignalsClientCertificatesSelectors,
      base::Value(policy_value.Clone()));

  em::GenerateChromeProfileChallengeResponse challenge_response;
  challenge_response.set_challenge("test_challenge");

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  // Initial attempt: challenge succeeds, upload returns transient error
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_SUCCESS, challenge_response));

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, "test_challenge", policy_value.Clone()),
          _, _));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Run pending task to trigger initial report generation and upload attempt.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Second attempt: generate a NEW fresh challenge for the retry.
  em::GenerateChromeProfileChallengeResponse retry_challenge_response;
  retry_challenge_response.set_challenge("new_challenge_for_retry");

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(RunOnceCallback<0>(policy::DM_STATUS_SUCCESS,
                                   retry_challenge_response));

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, "new_challenge_for_retry",
              policy_value.Clone(), /*is_retrying=*/true),
          _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  // Simulate ReportUploader's retry backoff timer firing and notifying
  // listener.
  uploader_->NotifyReportWillRetry(ReportGenerationConfig(
      expected_trigger, ReportType::kProfileReport, expected_mode,
      /*use_cookies=*/false, "test_challenge", policy_value.Clone()));

  // Run pending tasks to execute generator callback and complete retry upload.
  task_environment_.FastForwardBy(base::TimeDelta());

  // After success on retry, next report cycle should be scheduled normally
  // if profile-open reporting is enabled.
  EXPECT_EQ(upload_report_on_profile_open_enabled(),
            scheduler_->IsNextReportScheduledForTesting());
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TriggerWhileRetryingIsQueuedAndHandled) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);

  base::ListValue policy_value;
  base::DictValue selector;
  base::DictValue issuer;
  issuer.Set("CN", "IssuerCN");
  selector.Set("ISSUER", std::move(issuer));
  policy_value.Append(std::move(selector));
  profile->GetTestingPrefService()->SetManagedPref(
      kSecuritySignalsClientCertificatesSelectors,
      base::Value(policy_value.Clone()));

  em::GenerateChromeProfileChallengeResponse challenge_response;
  challenge_response.set_challenge("test_challenge");

  em::GenerateChromeProfileChallengeResponse retry_challenge_response;
  retry_challenge_response.set_challenge("new_challenge_for_retry");

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_SUCCESS, challenge_response));

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  // Initial upload attempt.
  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, "test_challenge", policy_value.Clone()),
          _, _));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  task_environment_.FastForwardBy(base::TimeDelta());

  // ReportUploader informs scheduler of retry.
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(RunOnceCallback<0>(policy::DM_STATUS_SUCCESS,
                                   retry_challenge_response));

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              expected_trigger, ReportType::kProfileReport, expected_mode,
              /*use_cookies=*/false, "new_challenge_for_retry",
              policy_value.Clone(), /*is_retrying=*/true),
          _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  uploader_->NotifyReportWillRetry(ReportGenerationConfig(
      expected_trigger, ReportType::kProfileReport, expected_mode,
      /*use_cookies=*/false, "test_challenge", policy_value.Clone()));

  // While retry is in progress (generator task is queued), a new trigger
  // arrives (e.g. manual report).
  base::test::TestFuture<void> manual_report_future;
  scheduler_->UploadReport(manual_report_future.GetCallback());
  EXPECT_FALSE(manual_report_future.IsReady());

  // Run pending tasks to execute generator callback and complete retry upload.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Manual report callback was resolved upon retry completion.
  EXPECT_TRUE(manual_report_future.IsReady());
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       TransientErrorWithoutCertificates_SchedulesNextCycle) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);

  // Policy kSecuritySignalsClientCertificatesSelectors is NOT set, so no
  // certificates.

  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_)).Times(0);

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  ReportTrigger expected_trigger = upload_report_on_profile_open_enabled()
                                       ? ReportTrigger::kTriggerProfileOpened
                                       : ReportTrigger::kTriggerSecurity;
  SecuritySignalsMode expected_mode =
      upload_report_on_profile_open_enabled()
          ? SecuritySignalsMode::kSignalsAttached
          : SecuritySignalsMode::kSignalsOnly;

  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(
                      expected_trigger, ReportType::kProfileReport,
                      expected_mode, /*use_cookies=*/false, std::nullopt),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kTransientError));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // Trigger report upload which fails with transient error.
  task_environment_.FastForwardBy(base::TimeDelta());

  // Without certificate collection, transient error schedules next report 24h
  // later instead of backoff.
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       NoSecuritySignals_DoesNotListenToReportUploader) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");

  profile->GetTestingPrefService()->SetManagedPref(
      kCloudProfileReportingEnabled, std::make_unique<base::Value>(true));
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));

  EXPECT_CALL(
      *uploader_,
      SetRequestAndUpload(
          ReportGenerationConfig(
              ReportTrigger::kTriggerProfileOpened, ReportType::kProfileReport,
              SecuritySignalsMode::kNoSignals, /*use_cookies=*/false),
          _, _));

  CreateSchedulerForProfileReporting(profile);
  ASSERT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  task_environment_.FastForwardBy(base::TimeDelta());

  // Verify scheduler is NOT listening to uploader when no security signals
  EXPECT_FALSE(uploader_->HasListener(scheduler_.get()));
}

// Tests that the signals included in a successfully uploaded report are kept so
// that they can be displayed on chrome://connectors-internals.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       LastUploadedSignalsSetAfterSuccessfulUpload) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(
          ScheduleProfileRequestWithCertificatesGeneratorCallback(2)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForSignalsOnlyProfile();
  EXPECT_FALSE(scheduler_->GetLastUploadedSignals());

  // Fast forward to let the startup report complete.
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_EQ(GetLastUploadedCertificatesCount(), 2);
}

// Tests that a failed upload does not override the signals from the last
// successful upload.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       LastUploadedSignalsNotUpdatedAfterFailedUpload) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(
          ScheduleProfileRequestWithCertificatesGeneratorCallback(2)))
      .WillOnce(WithArgs<0>(
          ScheduleProfileRequestWithCertificatesGeneratorCallback(1)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForSignalsOnlyProfile();

  // Fast forward to let the startup report complete.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(GetLastUploadedCertificatesCount(), 2);

  // The next signals report fails to upload.
  auto failing_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*failing_uploader,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerSecurity,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kTransientError));
  scheduler_->QueueReportUploaderForTesting(std::move(failing_uploader));

  base::test::TestFuture<void> manual_report_future;
  scheduler_->UploadReport(manual_report_future.GetCallback());
  ASSERT_TRUE(manual_report_future.Wait());

  EXPECT_EQ(GetLastUploadedCertificatesCount(), 2);
}

// Tests that no signals are kept when the uploaded report does not contain
// security signals.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       LastUploadedSignalsNotSetForReportWithoutSignals) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                                      SecuritySignalsMode::kNoSignals),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  SetCloudProfileReportingPolicy(profile, true);
  CreateSchedulerForProfileReporting(profile);

  // Fast forward to let the startup report complete.
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_FALSE(scheduler_->GetLastUploadedSignals());
}

// Tests that the signals from the last successful upload are cleared when the
// scheduler is stopped after signals reporting is disabled.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       LastUploadedSignalsClearedWhenReportingStops) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(
          ScheduleProfileRequestWithCertificatesGeneratorCallback(2)));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(profile, false);
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  CreateSchedulerForProfileReporting(profile);

  // Fast forward to let the startup report complete.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(GetLastUploadedCertificatesCount(), 2);

  // Status reporting is always disabled for signals-only profiles, so a DM
  // token update stops status reporting. The signals are kept as long as
  // signals reporting is enabled.
  scheduler_->OnDMTokenUpdated();
  EXPECT_EQ(GetLastUploadedCertificatesCount(), 2);

  // Once signals reporting is disabled, the signals are cleared the next time
  // the scheduler is stopped.
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  scheduler_->OnDMTokenUpdated();
  EXPECT_FALSE(scheduler_->GetLastUploadedSignals());
}

// Tests that disabling status reporting stops the status reports, including the
// one in progress, and that a signals-only report replaces the latter. The
// abandoned report is dropped when it completes first, instead of being
// uploaded in place of the signals-only report (b:585266806, b:597359180).
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       StaleReportFromBeforeStopIsNotUploadedForNextReport) {
  std::vector<ChromeProfileRequestGenerator::ReportCallback>
      generator_callbacks;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .Times(2)
      .WillRepeatedly(CaptureCallback<0>(generator_callbacks));
  // Only the signals-only report is uploaded.
  ExpectUploadWithStatus(ProfileReportConfig(ReportTrigger::kTriggerSecurity,
                                             SecuritySignalsMode::kSignalsOnly),
                         ReportUploader::kSuccess);

  TestingProfile* profile = CreateStatusAndSignalsProfile();
  CreateSchedulerForProfileReporting(profile);
  EXPECT_TRUE(scheduler_->IsNextReportScheduledForTesting());

  // The profile-opened report, with status data and signals, starts being
  // generated, then status reporting is disabled. The periodic report stops,
  // a signals-only report replaces the one in progress, and a manual upload
  // waits for the signals-only report.
  ASSERT_NO_FATAL_FAILURE(
      StartReportThenDisableStatusReporting(profile, generator_callbacks));
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerSecurity);
  base::test::TestFuture<void> manual_report_future;
  scheduler_->UploadReport(manual_report_future.GetCallback());

  // The abandoned report completes first. It is dropped, and the scheduler
  // keeps waiting for the new report.
  std::move(generator_callbacks[0])
      .Run(CreateProfileRequestWithCertificates(/*certificates_count=*/1));
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerSecurity);
  EXPECT_FALSE(manual_report_future.IsReady());

  // The new report is uploaded once generated, and no status report is
  // scheduled.
  std::move(generator_callbacks[1])
      .Run(CreateProfileRequestWithCertificates(/*certificates_count=*/2));
  EXPECT_TRUE(manual_report_future.IsReady());
  EXPECT_EQ(GetLastUploadedCertificatesCount(), 2);
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

// Tests that a challenge fetched for a report that was abandoned when status
// reporting was disabled does not start a second generation for the next
// report (b:585266806).
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       StaleChallengeFromBeforeStopIsDropped) {
  TestingProfile* profile = CreateStatusAndSignalsProfile();
  base::ListValue cert_selectors =
      SetClientCertificatesSelectorsPolicy(profile);

  std::vector<policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback>
      challenge_callbacks;
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .Times(2)
      .WillRepeatedly(CaptureCallback<0>(challenge_callbacks));
  CreateSchedulerForProfileReporting(profile);

  ASSERT_NO_FATAL_FAILURE(
      StartReportThenDisableStatusReporting(profile, challenge_callbacks));

  // Only the new report is generated and uploaded, with its own challenge.
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  ExpectUploadWithStatus(
      ReportGenerationConfig(
          ReportTrigger::kTriggerSecurity, ReportType::kProfileReport,
          SecuritySignalsMode::kSignalsOnly,
          /*use_cookies=*/false, "new_challenge", std::move(cert_selectors)),
      ReportUploader::kSuccess);

  std::move(challenge_callbacks[0])
      .Run(policy::DM_STATUS_SUCCESS,
           CreateChallengeResponse("stale_challenge"));
  std::move(challenge_callbacks[1])
      .Run(policy::DM_STATUS_SUCCESS, CreateChallengeResponse("new_challenge"));
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

// Tests that a DM token update lets a signals-only report in progress complete,
// along with the manual upload waiting for it (b:597359180). On iOS, the DM
// token is updated every time policies are loaded.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       DMTokenUpdateKeepsSignalsOnlyReport) {
  ChromeProfileRequestGenerator::ReportCallback generator_callback;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(MoveArg<0>(&generator_callback));
  ExpectUploadWithStatus(
      ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                          SecuritySignalsMode::kSignalsOnly),
      ReportUploader::kSuccess);

  CreateSchedulerForSignalsOnlyProfile();

  // The profile-opened report starts being generated, and a manual upload
  // waits for it.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(generator_callback);
  base::test::TestFuture<void> manual_report_future;
  scheduler_->UploadReport(manual_report_future.GetCallback());

  // The DM token is updated while the report is being generated.
  scheduler_->OnDMTokenUpdated();
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerProfileOpened);
  EXPECT_FALSE(manual_report_future.IsReady());

  // The report is uploaded once generated.
  std::move(generator_callback)
      .Run(CreateProfileRequestWithCertificates(/*certificates_count=*/2));
  EXPECT_TRUE(manual_report_future.IsReady());
  EXPECT_EQ(GetLastUploadedCertificatesCount(), 2);
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

// Tests that a DM token update during the challenge fetch of a signals-only
// report lets the report complete with that challenge (b:597359180).
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       DMTokenUpdateDuringChallengeFetchKeepsSignalsOnlyReport) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue cert_selectors =
      SetClientCertificatesSelectorsPolicy(profile);

  policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
      challenge_callback;
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(MoveArg<0>(&challenge_callback));
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  ExpectUploadWithStatus(
      ReportGenerationConfig(
          ReportTrigger::kTriggerProfileOpened, ReportType::kProfileReport,
          SecuritySignalsMode::kSignalsOnly,
          /*use_cookies=*/false, "challenge", std::move(cert_selectors)),
      ReportUploader::kSuccess);

  CreateSchedulerForProfileReporting(profile);

  // The profile-opened report starts fetching a challenge.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(challenge_callback);

  // The DM token is updated while the challenge is being fetched.
  scheduler_->OnDMTokenUpdated();
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerProfileOpened);

  // The report is generated and uploaded with the challenge.
  std::move(challenge_callback)
      .Run(policy::DM_STATUS_SUCCESS, CreateChallengeResponse("challenge"));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

// Tests that a DM token update while the upload of a signals-only report waits
// to be retried lets the retry regenerate and upload the report (b:597359180).
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       DMTokenUpdateDuringRetryKeepsSignalsOnlyReport) {
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .Times(2)
      .WillRepeatedly(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  // The first upload attempt doesn't complete: it waits to be retried.
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _));

  CreateSchedulerForSignalsOnlyProfile();
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(uploader_->HasListener(scheduler_.get()));

  // The DM token is updated before the upload is retried.
  scheduler_->OnDMTokenUpdated();
  ASSERT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerProfileOpened);

  // The retry regenerates the report and uploads it.
  ExpectUploadWithStatus(
      ReportGenerationConfig(
          ReportTrigger::kTriggerProfileOpened, ReportType::kProfileReport,
          SecuritySignalsMode::kSignalsOnly,
          /*use_cookies=*/false, std::nullopt, base::ListValue(),
          /*is_retrying=*/true),
      ReportUploader::kSuccess);
  uploader_->NotifyReportWillRetry(ProfileReportConfig(
      ReportTrigger::kTriggerProfileOpened, SecuritySignalsMode::kSignalsOnly));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

// Tests that disabling status reporting lets a signals-only report in progress
// complete, and that a manual upload requested before keeps waiting for it
// (b:597359180).
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       DisablingStatusReportingKeepsSignalsOnlyReport) {
  ChromeProfileRequestGenerator::ReportCallback security_generator_callback;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()))
      .WillOnce(MoveArg<0>(&security_generator_callback));
  ExpectUploadWithStatus(
      ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                          SecuritySignalsMode::kSignalsAttached),
      ReportUploader::kSuccess);

  TestingProfile* profile = CreateStatusAndSignalsProfile();
  CreateSchedulerForProfileReporting(profile);

  // The profile-opened report, with status data and signals, is uploaded.
  task_environment_.FastForwardBy(base::TimeDelta());

  // A signals-only report starts being generated, and a manual upload is
  // requested meanwhile.
  auto second_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*second_uploader,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerSecurity,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  scheduler_->QueueReportUploaderForTesting(std::move(second_uploader));
  TriggerSecurityReport();
  ASSERT_TRUE(security_generator_callback);
  base::test::TestFuture<void> manual_report_future;
  scheduler_->UploadReport(manual_report_future.GetCallback());

  // Status reporting is disabled. The signals-only report goes on, and the
  // manual upload keeps waiting for it.
  SetCloudProfileReportingPolicy(profile, false);
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerSecurity);
  EXPECT_FALSE(manual_report_future.IsReady());

  // The signals-only report is uploaded once generated.
  std::move(security_generator_callback)
      .Run(CreateProfileRequestWithCertificates(/*certificates_count=*/1));
  EXPECT_TRUE(manual_report_future.IsReady());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsAddedMidReport) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  ExpectChallengeSuccess({"challenge_b"});
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile, SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened),
      /*expected_generations=*/2, upload_callback));

  // Multiple selector updates and triggers coalesce into one follow-up.
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);
  base::ListValue selectors_b =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                         "challenge_b", selectors_b.Clone()));
  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsChangedMidReport) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectChallengeSuccess({"challenge_a", "challenge_b"});
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile,
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_a",
                        selectors_a.Clone()),
      /*expected_generations=*/2, upload_callback));

  base::ListValue selectors_b =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                         "challenge_b", selectors_b.Clone()));
  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsClearedMidReport) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  // Only the first report fetches a challenge; the follow-up has no selectors.
  ExpectChallengeSuccess({"challenge_a"});
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile,
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_a",
                        selectors_a.Clone()),
      /*expected_generations=*/2, upload_callback));

  profile->GetTestingPrefService()->RemoveManagedPref(
      kSecuritySignalsClientCertificatesSelectors);
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity));
  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenSelectorsChangedDuringChallengeFetch) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
      challenge_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightChallengeFetch(
      profile, /*expected_generations=*/1, challenge_callback));

  base::ListValue selectors_b =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectUploadWithStatus(SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened,
                                           "challenge_ab", selectors_b.Clone()),
                         ReportUploader::kSuccess);
  std::move(challenge_callback)
      .Run(policy::DM_STATUS_SUCCESS, CreateChallengeResponse("challenge_ab"));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsChangedDuringFailedChallengeFetch) {
  // Non-transient failure proceeds without a challenge, keeping snapshot [A].
  ExpectSecurityTriggerKeptWhenSelectorsChangedDuringUnusableChallenge(
      policy::DM_STATUS_REQUEST_INVALID, /*response_challenge=*/std::nullopt);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsChangedDuringEmptyChallengeFetch) {
  ExpectSecurityTriggerKeptWhenSelectorsChangedDuringUnusableChallenge(
      policy::DM_STATUS_SUCCESS, /*response_challenge=*/"");
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenSelectorsClearedDuringChallengeFetch) {
  ExpectSecurityTriggerDroppedWhenSelectorsClearedDuringChallengeFetch(
      policy::DM_STATUS_SUCCESS, /*response_challenge=*/"challenge_a");
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenSelectorsClearedDuringFailedChallengeFetch) {
  ExpectSecurityTriggerDroppedWhenSelectorsClearedDuringChallengeFetch(
      policy::DM_STATUS_REQUEST_FAILED, /*response_challenge=*/std::nullopt);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsReaddedAfterClearedDuringFailedFetch) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ReportUploader::ReportCallback upload_callback;
  ExpectUploadAndCaptureCallback(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened), upload_callback);
  policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
      challenge_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightChallengeFetch(
      profile, /*expected_generations=*/2, challenge_callback,
      /*follow_up_challenge=*/"challenge_a2"));

  // The selectors are cleared while the challenge fetch is in flight and the
  // fetch fails, so the report collects no certificates.
  profile->GetTestingPrefService()->RemoveManagedPref(
      kSecuritySignalsClientCertificatesSelectors);
  std::move(challenge_callback)
      .Run(policy::DM_STATUS_REQUEST_FAILED,
           em::GenerateChromeProfileChallengeResponse());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(upload_callback);

  // Re-adding the original selectors during the upload still needs a follow-up
  // that collects certificates.
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                         "challenge_a2", selectors_a.Clone()));
  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenSelectorsRevertedMidReport) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectChallengeSuccess({"challenge_a"});
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile,
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_a",
                        selectors_a.Clone()),
      /*expected_generations=*/1, upload_callback));

  SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenInputsUnchanged) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectChallengeSuccess({"challenge_a"});
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile,
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_a",
                        selectors_a.Clone()),
      /*expected_generations=*/1, upload_callback));

  // Queue a policy-change trigger without changing selectors or cookies.
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenChallengeFetchFailsAndSelectorsUnchanged) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectUploadWithStatus(SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened,
                                           std::nullopt, selectors_a.Clone()),
                         ReportUploader::kSuccess);
  policy::CloudPolicyClient::GenerateChromeProfileChallengeCallback
      challenge_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightChallengeFetch(
      profile, /*expected_generations=*/1, challenge_callback));

  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  std::move(challenge_callback)
      .Run(policy::DM_STATUS_REQUEST_INVALID,
           em::GenerateChromeProfileChallengeResponse());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedOnTransientError) {
  ExpectSecurityTriggerDroppedOnUploadError(ReportUploader::kTransientError);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedOnPersistentError) {
  ExpectSecurityTriggerDroppedOnUploadError(ReportUploader::kPersistentError);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       RetryRefreshesSelectorsSnapshot) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectChallengeSuccess({"challenge_a", "challenge_b"});
  ExpectProfileGenerations(2);
  ReportGenerationConfig initial_config = SignalsOnlyConfig(
      ReportTrigger::kTriggerProfileOpened, "challenge_a", selectors_a.Clone());
  EXPECT_CALL(*uploader_, SetRequestAndUpload(initial_config, _, _));

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  base::ListValue selectors_b =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_b",
                        selectors_b.Clone(), /*is_retrying=*/true),
      ReportUploader::kSuccess);
  uploader_->NotifyReportWillRetry(initial_config);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       RetryRefreshesSelectorsSnapshotWhenRetryFetchFails) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  EXPECT_CALL(*client_, GenerateChromeProfileChallenge(_))
      .WillOnce(RunOnceCallback<0>(policy::DM_STATUS_SUCCESS,
                                   CreateChallengeResponse("challenge_a")))
      .WillOnce(
          RunOnceCallback<0>(policy::DM_STATUS_REQUEST_INVALID,
                             em::GenerateChromeProfileChallengeResponse()));
  ExpectProfileGenerations(2);
  ReportGenerationConfig initial_config = SignalsOnlyConfig(
      ReportTrigger::kTriggerProfileOpened, "challenge_a", selectors_a.Clone());
  EXPECT_CALL(*uploader_, SetRequestAndUpload(initial_config, _, _));

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  // The selectors change during the first upload, before the retry starts.
  base::ListValue selectors_b =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  ReportUploader::ReportCallback retry_upload_callback;
  ExpectUploadAndCaptureCallback(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt,
                        selectors_b.Clone(), /*is_retrying=*/true),
      retry_upload_callback);
  uploader_->NotifyReportWillRetry(initial_config);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(retry_upload_callback);

  // The retry's challenge fetch failed, so the retry keeps the snapshot taken
  // when it started, and a trigger without a further selector change does not
  // need a follow-up.
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);
  FinishUploadAndExpectIdle(std::move(retry_upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsRevertedAfterRetryStarts) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectChallengeSuccess({"challenge_a", "challenge_b", "challenge_a2"});
  ExpectProfileGenerations(3);
  ReportGenerationConfig initial_config = SignalsOnlyConfig(
      ReportTrigger::kTriggerProfileOpened, "challenge_a", selectors_a.Clone());
  EXPECT_CALL(*uploader_, SetRequestAndUpload(initial_config, _, _));

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  base::ListValue selectors_b =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  ReportUploader::ReportCallback retry_upload_callback;
  ExpectUploadAndCaptureCallback(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_b",
                        selectors_b.Clone(), /*is_retrying=*/true),
      retry_upload_callback);
  uploader_->NotifyReportWillRetry(initial_config);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(retry_upload_callback);

  // Reverting back to `selectors_a` only triggers a follow-up if the retry
  // replaced the initial snapshot with `selectors_b`.
  SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                         "challenge_a2", selectors_a.Clone()));
  FinishUploadAndExpectIdle(std::move(retry_upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerNotSynthesizedWithoutPendingTrigger) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectChallengeSuccess({"challenge_a"});
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile,
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, "challenge_a",
                        selectors_a.Clone()),
      /*expected_generations=*/1, upload_callback));

  // Change selectors without queueing `kTriggerSecurity`.
  SetClientCertificatesSelectorsPolicy(profile, "IssuerB");

  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenSelectorsChangedMidAttachedSignalsReport) {
  TestingProfile* profile = CreateStatusAndSignalsProfile();
  base::ListValue selectors_a =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerA");
  ExpectChallengeSuccess({"challenge_a", "challenge_b"});
  ReportUploader::ReportCallback upload_callback;
  ASSERT_NO_FATAL_FAILURE(StartInFlightReport(
      profile,
      ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                          SecuritySignalsMode::kSignalsAttached,
                          /*use_cookies=*/false, "challenge_a",
                          selectors_a.Clone()),
      /*expected_generations=*/2, upload_callback));

  base::ListValue selectors_b =
      SetClientCertificatesSelectorsPolicy(profile, "IssuerB");
  TriggerSecurityReport(SecurityReportTrigger::kPolicyChange);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                         "challenge_b", selectors_b.Clone()));
  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenCookieInsertedMidReport) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true, /*use_cookies=*/true);
  ExpectProfileGenerations(2);
  ReportUploader::ReportCallback upload_callback;
  ExpectUploadAndCaptureCallback(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt, {},
                        /*is_retrying=*/false, /*use_cookies=*/true),
      upload_callback);

  TestProfileReportSchedulerDelegate& delegate =
      CreateSchedulerForProfileWithTestDelegate(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(upload_callback);

  InsertCookieAndFlush(delegate);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                         std::nullopt, {},
                                         /*is_retrying=*/false,
                                         /*use_cookies=*/true));
  FinishUploadAndExpectIdle(std::move(upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenCookieGenerationMatchesActiveSnapshot) {
  // Keep `use_cookies` disabled so `OnReportGenerated()` does not overwrite the
  // snapshot taken by `StartReportGeneration()`.
  TestingProfile* profile = CreateSignalsOnlyProfile();
  ChromeProfileRequestGenerator::ReportCallback generator_callback;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()))
      .WillOnce(MoveArg<0>(&generator_callback));
  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened),
      ReportUploader::kSuccess);

  TestProfileReportSchedulerDelegate& delegate =
      CreateSchedulerForProfileWithTestDelegate(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity));

  // The cookie insertion advances the generation synchronously and posts its
  // trigger task. Start the report before that posted task runs, so the
  // report's snapshot already includes the new generation.
  delegate.NotifyCookieChange(net::CookieChangeCause::INSERTED);
  EXPECT_EQ(delegate.GetCookieChangeGeneration(), 1u);
  TriggerSecurityReport(SecurityReportTrigger::kTimer);
  ASSERT_TRUE(generator_callback);

  // Deliver the posted `kCookieChange` trigger while the report is active.
  task_environment_.FastForwardBy(base::TimeDelta());
  std::move(generator_callback)
      .Run(CreateProfileRequestWithCertificates(/*certificates_count=*/0));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerDroppedWhenCookieInsertedBeforeUploadIsSent) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true, /*use_cookies=*/true);
  ChromeProfileRequestGenerator::ReportCallback generator_callback;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(MoveArg<0>(&generator_callback));
  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt, {},
                        /*is_retrying=*/false, /*use_cookies=*/true),
      ReportUploader::kSuccess);

  TestProfileReportSchedulerDelegate& delegate =
      CreateSchedulerForProfileWithTestDelegate(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(generator_callback);

  // A sign-in while signals are still being collected queues
  // `kTriggerSecurity`, but the upload sent afterwards already carries the new
  // cookie, so no follow-up report is needed.
  InsertCookieAndFlush(delegate);
  std::move(generator_callback)
      .Run(CreateProfileRequestWithCertificates(/*certificates_count=*/0));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       RetryRefreshesCookieGenerationSnapshot) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true, /*use_cookies=*/true);
  ExpectProfileGenerations(2);
  ReportGenerationConfig initial_config =
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt, {},
                        /*is_retrying=*/false, /*use_cookies=*/true);
  EXPECT_CALL(*uploader_, SetRequestAndUpload(initial_config, _, _));

  TestProfileReportSchedulerDelegate& delegate =
      CreateSchedulerForProfileWithTestDelegate(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  // A sign-in during the first upload queues `kTriggerSecurity`. The retry
  // resends the report with the new cookie, so it covers the sign-in.
  InsertCookieAndFlush(delegate);

  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt, {},
                        /*is_retrying=*/true, /*use_cookies=*/true),
      ReportUploader::kSuccess);
  uploader_->NotifyReportWillRetry(initial_config);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenCookieInsertedAfterRetryIsSent) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true, /*use_cookies=*/true);
  ExpectProfileGenerations(3);
  ReportGenerationConfig initial_config =
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt, {},
                        /*is_retrying=*/false, /*use_cookies=*/true);
  EXPECT_CALL(*uploader_, SetRequestAndUpload(initial_config, _, _));

  TestProfileReportSchedulerDelegate& delegate =
      CreateSchedulerForProfileWithTestDelegate(profile);
  task_environment_.FastForwardBy(base::TimeDelta());

  ReportUploader::ReportCallback retry_upload_callback;
  ExpectUploadAndCaptureCallback(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened, std::nullopt, {},
                        /*is_retrying=*/true, /*use_cookies=*/true),
      retry_upload_callback);
  uploader_->NotifyReportWillRetry(initial_config);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(retry_upload_callback);

  // A sign-in after the retry was sent is not covered by it.
  InsertCookieAndFlush(delegate);

  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity,
                                         std::nullopt, {},
                                         /*is_retrying=*/false,
                                         /*use_cookies=*/true));
  FinishUploadAndExpectIdle(std::move(retry_upload_callback));
}

TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       SecurityTriggerKeptWhenCookieInsertedDuringCookielessReport) {
  TestingProfile* profile = CreateSignalsOnlyProfile();
  ChromeProfileRequestGenerator::ReportCallback generator_callback;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(MoveArg<0>(&generator_callback))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  ExpectUploadWithStatus(
      SignalsOnlyConfig(ReportTrigger::kTriggerProfileOpened),
      ReportUploader::kSuccess);

  TestProfileReportSchedulerDelegate& delegate =
      CreateSchedulerForProfileWithTestDelegate(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(generator_callback);

  // The upload does not send cookies, so a sign-in during signal collection is
  // not covered by it and still needs a follow-up report.
  InsertCookieAndFlush(delegate);
  ExpectFollowUpUpload(SignalsOnlyConfig(ReportTrigger::kTriggerSecurity));
  std::move(generator_callback)
      .Run(CreateProfileRequestWithCertificates(/*certificates_count=*/0));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Uses a real ChromeProfileRequestGenerator, so that signals reports come back
// to the scheduler after signals collection and device attestation, as they do
// in production.
class RequestGeneratorProfileSecuritySignalsReportSchedulerTest
    : public EnabledProfileSecuritySignalsReportSchedulerTest {
 protected:
  void TearDown() override {
    // The request generator of the scheduler points to `signals_aggregator_`.
    scheduler_.reset();
    EnabledProfileSecuritySignalsReportSchedulerTest::TearDown();
  }

  // Creates a profile for which status reporting and security signals
  // reporting are enabled, and a scheduler for it that uses a real request
  // generator.
  TestingProfile* CreateSchedulerWithRequestGenerator() {
    TestingProfile* profile = CreateStatusAndSignalsProfile(
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories());

    // The mock request generator is not used.
    profile_request_generator_ = nullptr;
    profile_request_generator_ptr_.reset();
    CreateSchedulerForProfileReporting(
        profile, std::make_unique<ChromeProfileRequestGenerator>(
                     profile->GetPath(), &report_delegate_factory_,
                     &signals_aggregator_));
    return profile;
  }

  ::testing::StrictMock<device_signals::MockSignalsAggregator>
      signals_aggregator_;
};

// Regression test for b:585266806: a report whose generation was abandoned when
// status reporting was disabled completes, after device attestation, while the
// signals-only report that replaced it is being uploaded. It must be dropped
// instead of being handed to the busy uploader.
TEST_F(RequestGeneratorProfileSecuritySignalsReportSchedulerTest,
       StaleReportFromBeforeStopIsDroppedDuringNextUpload) {
  std::vector<device_signals::SignalsAggregator::GetSignalsCallback>
      signals_callbacks;
  EXPECT_CALL(signals_aggregator_, GetSignals(_, _))
      .Times(2)
      .WillRepeatedly(CaptureCallback<1>(signals_callbacks));

  TestingProfile* profile = CreateSchedulerWithRequestGenerator();

  ASSERT_NO_FATAL_FAILURE(
      StartReportThenDisableStatusReporting(profile, signals_callbacks));

  // The new report is generated first, and its upload starts.
  ReportUploader::ReportCallback upload_callback;
  ExpectUploadAndCaptureCallback(
      ProfileReportConfig(ReportTrigger::kTriggerSecurity,
                          SecuritySignalsMode::kSignalsOnly),
      upload_callback);
  std::move(signals_callbacks[1])
      .Run(device_signals::SignalsAggregationResponse());
  ASSERT_TRUE(upload_callback);

  // The abandoned report completes during the upload, and is dropped.
  std::move(signals_callbacks[0])
      .Run(device_signals::SignalsAggregationResponse());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerSecurity);

  // The upload of the new report completes.
  std::move(upload_callback).Run(ReportUploader::kSuccess);
  EXPECT_TRUE(scheduler_->GetLastUploadedSignals());
  EXPECT_EQ(scheduler_->GetActiveTriggerForTesting(),
            ReportTrigger::kTriggerNone);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// Tests that disabling status reporting during a signals-only upload lets the
// upload complete and restart the periodic signals timer.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       StatusReportingDisabledDuringSignalsOnlyUploadKeepsTimer) {
  TestingProfile* profile = CreateStatusAndSignalsProfile();
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                                      SecuritySignalsMode::kSignalsAttached),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);

  ReportUploader::ReportCallback signals_upload_callback;
  auto second_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*second_uploader,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerSecurity,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce([&](const ReportGenerationConfig&, ReportRequestQueue,
                    ReportUploader::ReportCallback callback) {
        signals_upload_callback = std::move(callback);
      });
  scheduler_->QueueReportUploaderForTesting(std::move(second_uploader));

  task_environment_.FastForwardBy(
      UserSecuritySignalsService::GetSecurityUploadCadence());
  ASSERT_TRUE(signals_upload_callback);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);

  // Disabling status reporting while a signals-only upload is in progress
  // must preserve the upload and allow it to re-arm the periodic timer.
  SetCloudProfileReportingPolicy(profile, false);

  auto third_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*third_uploader,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerSecurity,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  scheduler_->QueueReportUploaderForTesting(std::move(third_uploader));

  std::move(signals_upload_callback).Run(ReportUploader::kSuccess);
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  task_environment_.FastForwardBy(
      UserSecuritySignalsService::GetSecurityUploadCadence());

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);
}

// Tests that a security trigger queued behind a status report without signals
// still runs after disabling status reporting abandons that report.
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       StatusReportingDisabledDuringStatusUploadPreservesPendingSecurity) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(profile, true);
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/false);
  SetLastUploadInHour(base::Hours(1), profile);
  profile->GetTestingPrefService()->SetString(kLastUploadVersion,
                                              chrome::kChromeVersion);

  ReportUploader::ReportCallback status_upload_callback;
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerProfileOpened,
                                      SecuritySignalsMode::kNoSignals),
                  _, _))
      .WillOnce([&](const ReportGenerationConfig&, ReportRequestQueue,
                    ReportUploader::ReportCallback callback) {
        status_upload_callback = std::move(callback);
      });

  CreateSchedulerForProfileReporting(profile);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(status_upload_callback);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);

  // Enabling signals while a no-signals status upload is in progress queues
  // a pending security trigger.
  SetUserSecuritySignalsPolicy(profile, /*enabled=*/true);
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .WillOnce(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  auto second_uploader = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*second_uploader,
              SetRequestAndUpload(
                  ProfileReportConfig(ReportTrigger::kTriggerSecurity,
                                      SecuritySignalsMode::kSignalsOnly),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  scheduler_->QueueReportUploaderForTesting(std::move(second_uploader));

  // Disabling status reporting aborts the status upload while preserving and
  // running the pending security trigger.
  SetCloudProfileReportingPolicy(profile, false);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  ::testing::Mock::VerifyAndClearExpectations(client_);
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(EnabledProfileSecuritySignalsReportSchedulerTest,
       IsolatedProfile_BlocksStatusReportsAndProfileOpenedTrigger) {
  base::test::ScopedFeatureList feature_list{
      enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2};
  TestingProfile* parent_profile =
      profile_manager_.CreateTestingProfile("profile");
  SetCloudProfileReportingPolicy(parent_profile, true);
  SetUserSecuritySignalsPolicy(parent_profile, /*enabled=*/true,
                               /*use_cookies=*/true);

  TestingProfile* isolated_profile =
      TestingProfile::Builder().BuildIncognito(parent_profile);
  profile_metrics::SetBrowserProfileType(
      isolated_profile,
      profile_metrics::BrowserProfileType::kEnterpriseIsolated);
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());

  // Neither status report timer nor kTriggerProfileOpened should fire at
  // startup for an Isolated Mode profile.
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_)).Times(0);
  EXPECT_CALL(*uploader_, SetRequestAndUpload(_, _, _)).Times(0);

  CreateSchedulerForProfileReporting(isolated_profile);
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());
  ::testing::Mock::VerifyAndClearExpectations(profile_request_generator_);
  ::testing::Mock::VerifyAndClearExpectations(uploader_);

  // When a security event (e.g., cookie sign-in) or manual upload is triggered,
  // it must upload a signals-only report (`kTriggerSecurity` / `kSignalsOnly`)
  // and never schedule a 24-hour status report timer.
  EXPECT_CALL(*profile_request_generator_, OnGenerate(_))
      .Times(2)
      .WillRepeatedly(WithArgs<0>(ScheduleProfileRequestGeneratorCallback()));
  EXPECT_CALL(*uploader_,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerSecurity,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kSignalsOnly,
                                         /*use_cookies=*/true),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));

  auto uploader_manual = std::make_unique<MockReportUploader>();
  EXPECT_CALL(*uploader_manual,
              SetRequestAndUpload(
                  ReportGenerationConfig(ReportTrigger::kTriggerSecurity,
                                         ReportType::kProfileReport,
                                         SecuritySignalsMode::kSignalsOnly,
                                         /*use_cookies=*/true),
                  _, _))
      .WillOnce(RunOnceCallback<2>(ReportUploader::kSuccess));
  scheduler_->QueueReportUploaderForTesting(std::move(uploader_manual));

  static_cast<ReportSchedulerDesktop*>(scheduler_->GetDelegateForTesting())
      ->OnReportEventTriggered(SecurityReportTrigger::kCookieChange);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  scheduler_->UploadReport(base::DoNothing());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(scheduler_->IsNextReportScheduledForTesting());

  histogram_tester_.ExpectUniqueSample(kSignalsReportingModeMetricName, 2, 2);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace enterprise_reporting
