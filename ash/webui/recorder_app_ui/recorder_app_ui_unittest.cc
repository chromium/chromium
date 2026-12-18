// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/webui/recorder_app_ui/recorder_app_ui.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ash/constants/ash_features.h"
#include "ash/webui/recorder_app_ui/mojom/recorder_app.mojom.h"
#include "ash/webui/recorder_app_ui/recorder_app_ui_delegate.h"
#include "base/files/file_path.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chromeos/services/machine_learning/public/cpp/fake_service_connection.h"
#include "chromeos/services/machine_learning/public/cpp/service_connection.h"
#include "chromeos/services/machine_learning/public/mojom/soda.mojom.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/test/test_structured_metrics_recorder.h"
#include "components/prefs/testing_pref_service.h"
#include "components/soda/constants.h"
#include "components/soda/mock_soda_installer.h"
#include "components/soda/pref_names.h"
#include "components/soda/soda_installer.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/message_center/message_center.h"
#include "url/url_util.h"

namespace ash {

namespace {

namespace cros_events = metrics::structured::events::v2::cr_os_events;

class FakeRecorderAppUIDelegate : public RecorderAppUIDelegate {
 public:
  std::u16string GetLanguageDisplayName(
      speech::LanguageCode language_code) override {
    return std::u16string();
  }
  std::string GetDefaultTranscriptionLanguage() override { return "en-US"; }
  void OpenAiFeedbackDialog(const std::string& description_template) override {}
  bool CanUseGenerativeAiForCurrentProfile() override { return false; }
  bool CanUseSpeakerLabelForCurrentProfile() override { return false; }
  void RecordSpeakerLabelConsent(
      const sync_pb::UserConsentTypes::RecorderSpeakerLabelConsent& consent)
      override {}
};

class FakeSodaClient : public chromeos::machine_learning::mojom::SodaClient {
 public:
  void OnStart() override {}
  void OnStop() override {}
  void OnSpeechRecognizerEvent(
      chromeos::machine_learning::mojom::SpeechRecognizerEventPtr event)
      override {}
};

}  // namespace

class RecorderAppUITest : public testing::Test {
 protected:
  RecorderAppUITest() = default;
  RecorderAppUITest(const RecorderAppUITest&) = delete;
  RecorderAppUITest& operator=(const RecorderAppUITest&) = delete;
  ~RecorderAppUITest() override = default;

  void SetUp() override {
    metrics_recorder_ =
        std::make_unique<metrics::structured::TestStructuredMetricsRecorder>();
    metrics_recorder_->Initialize();
  }

  void TearDown() override { metrics_recorder_.reset(); }

 protected:
  std::unique_ptr<metrics::structured::TestStructuredMetricsRecorder>
      metrics_recorder_;
};

TEST_F(RecorderAppUITest, TestRecordCrosEvent_HasEventTimestamp) {
  cros_events::CameraApp_StartSession expected_event;
  expected_event.SetLaunchType(
      static_cast<cros_events::CameraAppLaunchType>(1));
  expected_event.SetLanguage(5);

  cros_events::CameraApp_StartSession input_event;
  input_event.SetLaunchType(static_cast<cros_events::CameraAppLaunchType>(1));
  input_event.SetLanguage(5);
  input_event.SetRecordedTimeSinceBoot(base::Seconds(1000));

  std::vector<metrics::structured::Event> events;
  events.emplace_back(std::move(input_event));
  RecorderAppUI::RecordStructuredMetricsForTesting(std::move(events));

  const std::vector<metrics::structured::Event>& recorded_events =
      metrics_recorder_->GetEvents();
  ASSERT_EQ(recorded_events.size(), 1U);

  auto& received_event = recorded_events[0];
  EXPECT_EQ(received_event.event_name(), expected_event.event_name());
  EXPECT_EQ(received_event.metric_values(), expected_event.metric_values());
  EXPECT_TRUE(received_event.has_system_uptime());
}

TEST_F(RecorderAppUITest, TestComputeEventUptime_ValidTimes) {
  base::TimeDelta system_uptime = base::Seconds(4000);
  base::TimeDelta system_timestamp = base::Seconds(10000);
  base::TimeDelta event_timestamp = base::Seconds(7000);
  base::TimeDelta expected_event_uptime = base::Seconds(1000);
  EXPECT_EQ(expected_event_uptime,
            RecorderAppUI::ComputeEventUptimeForTesting(
                system_uptime, system_timestamp, event_timestamp));
}

TEST_F(RecorderAppUITest,
       TestComputeEventUptime_EventTimestampLaterThanSystemTimestamp) {
  base::TimeDelta system_uptime = base::Seconds(4000);
  base::TimeDelta system_timestamp = base::Seconds(10000);
  base::TimeDelta event_timestamp = base::Seconds(11000);
  base::TimeDelta expected_event_uptime = base::Seconds(4000);
  EXPECT_EQ(expected_event_uptime,
            RecorderAppUI::ComputeEventUptimeForTesting(
                system_uptime, system_timestamp, event_timestamp));
}

class RecorderAppUISodaTest : public testing::Test {
 protected:
  void SetUp() override {
    scheme_registry_ = std::make_unique<url::ScopedSchemeRegistryForTests>();
    url::AddStandardScheme(content::kChromeUIScheme, url::SCHEME_WITH_HOST);
    url::AddStandardScheme(content::kChromeUIUntrustedScheme,
                           url::SCHEME_WITH_HOST);
    static constexpr const char* kNonWildcardDomainNonPortSchemes[] = {
        content::kChromeUIScheme,
    };
    ContentSettingsPattern::SetNonWildcardDomainNonPortSchemes(
        kNonWildcardDomainNonPortSchemes);
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kOnDeviceSpeechRecognition},
        /*disabled_features=*/{features::kConchExpandTranscriptionLanguage,
                               features::kConchLargeModel});
    speech::SodaInstaller::RegisterLocalStatePrefs(local_state_.registry());
    soda_installer_ =
        std::make_unique<testing::NiceMock<speech::MockSodaInstaller>>();
    ON_CALL(*soda_installer_, GetSodaBinaryPath())
        .WillByDefault(testing::Return(base::FilePath("/soda/lib")));
    ON_CALL(*soda_installer_, GetLanguagePath(testing::_))
        .WillByDefault(testing::Return(base::FilePath("/soda/lang")));
    chromeos::machine_learning::ServiceConnection::
        UseFakeServiceConnectionForTesting(&fake_ml_service_);
    fake_ml_service_.Initialize();
    message_center::MessageCenter::Initialize();

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        &browser_context_, /*instance=*/nullptr);
    test_web_ui_.set_web_contents(web_contents_.get());
    recorder_app_ui_ = std::make_unique<RecorderAppUI>(
        &local_state_, &test_web_ui_,
        std::make_unique<FakeRecorderAppUIDelegate>(),
        /*media_device_salt_service=*/nullptr);
    recorder_app_ui_->BindInterface(page_handler_.BindNewPipeAndPassReceiver());
  }

  void TearDown() override {
    page_handler_.reset();
    recorder_app_ui_.reset();
    test_web_ui_.set_web_contents(nullptr);
    web_contents_.reset();
    message_center::MessageCenter::Shutdown();
    chromeos::machine_learning::ServiceConnection::
        UseFakeServiceConnectionForTesting(nullptr);
    soda_installer_.reset();
    scheme_registry_.reset();
  }

  std::unique_ptr<url::ScopedSchemeRegistryForTests> scheme_registry_;
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<testing::NiceMock<speech::MockSodaInstaller>> soda_installer_;
  chromeos::machine_learning::FakeServiceConnectionImpl fake_ml_service_;
  content::TestBrowserContext browser_context_;
  std::unique_ptr<content::WebContents> web_contents_;
  content::TestWebUI test_web_ui_;
  std::unique_ptr<RecorderAppUI> recorder_app_ui_;
  mojo::Remote<recorder_app::mojom::PageHandler> page_handler_;
};

TEST_F(RecorderAppUISodaTest,
       InstallSodaRefreshesUninstallTimerOnlyWhenInstalled) {
  soda_installer_->NotifySodaInstalledForTesting(speech::LanguageCode::kNone);
  soda_installer_->NotifySodaInstalledForTesting(speech::LanguageCode::kEnUs);
  soda_installer_->SetUninstallTimer(&local_state_, "en-US");
  const base::Time initial_deletion_time =
      local_state_.GetTime(prefs::kSodaEnUsScheduledDeletionTime);

  task_environment_.FastForwardBy(base::Days(15));
  const base::Time expected_refreshed_time = base::Time::Now() + base::Days(30);
  base::test::TestFuture<void> installed_future;
  page_handler_->InstallSoda("en-US", installed_future.GetCallback());
  ASSERT_TRUE(installed_future.Wait());
  EXPECT_GT(expected_refreshed_time, initial_deletion_time);
  EXPECT_EQ(local_state_.GetTime(prefs::kSodaEnUsScheduledDeletionTime),
            expected_refreshed_time);

  // Unavailable languages do not touch their scheduled deletion timer.
  base::test::TestFuture<void> unavailable_future;
  page_handler_->InstallSoda("fr-FR", unavailable_future.GetCallback());
  ASSERT_TRUE(unavailable_future.Wait());
  EXPECT_TRUE(
      local_state_.GetTime(prefs::kSodaFrFrScheduledDeletionTime).is_null());

  // Downloading languages do not refresh the timer prematurely.
  soda_installer_->UninstallSodaForTesting();
  soda_installer_->NotifySodaProgressForTesting(50,
                                                speech::LanguageCode::kEnUs);
  task_environment_.FastForwardBy(base::Days(5));
  base::test::TestFuture<void> installing_future;
  page_handler_->InstallSoda("en-US", installing_future.GetCallback());
  ASSERT_TRUE(installing_future.Wait());
  EXPECT_EQ(local_state_.GetTime(prefs::kSodaEnUsScheduledDeletionTime),
            expected_refreshed_time);
}

TEST_F(RecorderAppUISodaTest, LoadSpeechRecognizerRefreshesUninstallTimer) {
  FakeSodaClient client;
  mojo::Receiver<chromeos::machine_learning::mojom::SodaClient> client_receiver(
      &client);
  mojo::Remote<chromeos::machine_learning::mojom::SodaRecognizer> recognizer;

  // Loading before SODA is installed fails without arming the deletion timer.
  base::test::TestFuture<bool> not_installed_future;
  page_handler_->LoadSpeechRecognizer(
      "en-US", client_receiver.BindNewPipeAndPassRemote(),
      recognizer.BindNewPipeAndPassReceiver(),
      not_installed_future.GetCallback());
  EXPECT_FALSE(not_installed_future.Get());
  EXPECT_TRUE(
      local_state_.GetTime(prefs::kSodaEnUsScheduledDeletionTime).is_null());

  soda_installer_->NotifySodaInstalledForTesting(speech::LanguageCode::kNone);
  soda_installer_->NotifySodaInstalledForTesting(speech::LanguageCode::kEnUs);
  soda_installer_->SetUninstallTimer(&local_state_, "en-US");

  task_environment_.FastForwardBy(base::Days(15));
  const base::Time expected_refreshed_time = base::Time::Now() + base::Days(30);
  client_receiver.reset();
  recognizer.reset();
  base::test::TestFuture<bool> loaded_future;
  page_handler_->LoadSpeechRecognizer(
      "en-US", client_receiver.BindNewPipeAndPassRemote(),
      recognizer.BindNewPipeAndPassReceiver(), loaded_future.GetCallback());
  EXPECT_TRUE(loaded_future.Get());
  EXPECT_EQ(local_state_.GetTime(prefs::kSodaEnUsScheduledDeletionTime),
            expected_refreshed_time);
}

}  // namespace ash
