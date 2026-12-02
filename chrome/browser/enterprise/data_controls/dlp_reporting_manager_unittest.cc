// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_controls/dlp_reporting_manager.h"

#include <memory>

#include "base/check.h"
#include "base/files/scoped_temp_dir.h"
#include "base/rand_util.h"
#include "base/task/thread_pool.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/data_controls/dlp_reporting_manager.h"
#include "chrome/browser/enterprise/data_controls/dlp_reporting_manager_test_helper.h"
#include "chrome/browser/policy/messaging_layer/public/report_client.h"
#include "chrome/browser/policy/messaging_layer/public/report_client_test_util.h"
#include "components/account_id/account_id.h"
#include "components/enterprise/common/proto/synced/dlp_policy_event.pb.h"
#include "components/enterprise/data_controls/core/browser/dlp_histogram_helper.h"
#include "components/enterprise/data_controls/core/browser/rule.h"
#include "components/reporting/client/mock_report_queue.h"
#include "components/reporting/encryption/primitives.h"
#include "components/reporting/storage/test_storage_module.h"
#include "components/reporting/util/status.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/test/base/testing_browser_process.h"
#include "chromeos/ash/components/policy/device_local_account/device_local_account_type.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user.h"
#include "google_apis/gaia/gaia_id.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

using ::testing::_;
using ::testing::Mock;

namespace data_controls {

namespace {
const char kCompanyUrl[] = "company.com";
const char kFilename[] = "example.txt";
const char kRuleName[] = "ruleName";
const char kRuleId[] = "obfuscatedId";
}  // namespace

class DlpReportingManagerTest : public testing::Test {
 protected:
  DlpReportingManagerTest() = default;

  void SetUp() override {
    testing::Test::SetUp();
    test_reporting_ = ::reporting::ReportingClient::TestEnvironment::
        CreateWithStorageModule();
    // In tests Manager can only be created after TestEnvironment.
    manager_ = std::make_unique<DlpReportingManager>();
    SetReportQueueForReportingManager(
        manager_.get(), events_,
        base::ThreadPool::CreateSequencedTaskRunner({}));
  }

 protected:
#if BUILDFLAG(IS_CHROMEOS)
  void ReportEventAndCheckComponent(
      Component rule_component,
      DlpPolicyEventDestination_Component event_component,
      unsigned int event_number) {
    manager_->ReportEvent(kCompanyUrl, rule_component,
                          Rule::Restriction::kClipboard, Rule::Level::kBlock,
                          kRuleName, kRuleId);

    ASSERT_EQ(events_.size(), event_number + 1);
    EXPECT_EQ(events_[event_number].source().url(), kCompanyUrl);
    EXPECT_EQ(events_[event_number].destination().url(), "");
    EXPECT_EQ(events_[event_number].destination().component(), event_component);
    EXPECT_EQ(events_[event_number].restriction(),
              DlpPolicyEvent_Restriction_CLIPBOARD);
    EXPECT_EQ(events_[event_number].mode(), DlpPolicyEvent_Mode_BLOCK);
    EXPECT_EQ(events_[event_number].triggered_rule_name(), kRuleName);
    EXPECT_EQ(events_[event_number].triggered_rule_id(), kRuleId);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<::reporting::ReportingClient::TestEnvironment>
      test_reporting_;
  std::unique_ptr<DlpReportingManager> manager_;
  std::vector<DlpPolicyEvent> events_;
  base::ScopedTempDir location_;
  uint8_t signature_verification_public_key_[reporting::kKeySize];
};

TEST_F(DlpReportingManagerTest, ReportEvent) {
  manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kPrinting,
                        Rule::Level::kBlock, kRuleName, kRuleId);

  EXPECT_EQ(manager_->events_reported(), 1u);
  EXPECT_EQ(events_.size(), 1u);
  EXPECT_EQ(events_[0].source().url(), kCompanyUrl);
  EXPECT_FALSE(events_[0].has_destination());
  EXPECT_EQ(events_[0].restriction(), DlpPolicyEvent_Restriction_PRINTING);
  EXPECT_EQ(events_[0].mode(), DlpPolicyEvent_Mode_BLOCK);
  EXPECT_EQ(events_[0].triggered_rule_name(), kRuleName);
  EXPECT_EQ(events_[0].triggered_rule_id(), kRuleId);
}

TEST_F(DlpReportingManagerTest, ReportEventWithUrlDst) {
  const std::string dst_url = "*";
  manager_->ReportEvent(kCompanyUrl, dst_url, Rule::Restriction::kClipboard,
                        Rule::Level::kBlock, kRuleName, kRuleId);

  EXPECT_EQ(manager_->events_reported(), 1u);
  EXPECT_EQ(events_.size(), 1u);
  EXPECT_EQ(events_[0].source().url(), kCompanyUrl);
  EXPECT_EQ(events_[0].destination().url(), dst_url);
  EXPECT_EQ(events_[0].destination().component(), DlpPolicyEventDestination_Component_UNDEFINED_COMPONENT);
  EXPECT_EQ(events_[0].restriction(), DlpPolicyEvent_Restriction_CLIPBOARD);
  EXPECT_EQ(events_[0].mode(), DlpPolicyEvent_Mode_BLOCK);
  EXPECT_EQ(events_[0].triggered_rule_name(), kRuleName);
  EXPECT_EQ(events_[0].triggered_rule_id(), kRuleId);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(DlpReportingManagerTest, ReportEventWithComponentDst) {
  ReportEventAndCheckComponent(Component::kArc,
                               DlpPolicyEventDestination_Component_ARC, 0u);
  ReportEventAndCheckComponent(Component::kCrostini,
                               DlpPolicyEventDestination_Component_CROSTINI,
                               1u);
  ReportEventAndCheckComponent(Component::kPluginVm,
                               DlpPolicyEventDestination_Component_PLUGIN_VM,
                               2u);
  ReportEventAndCheckComponent(Component::kUsb,
                               DlpPolicyEventDestination_Component_USB, 3u);
  ReportEventAndCheckComponent(Component::kDrive,
                               DlpPolicyEventDestination_Component_DRIVE, 4u);
  ReportEventAndCheckComponent(Component::kOneDrive,
                               DlpPolicyEventDestination_Component_ONEDRIVE,
                               5u);
  ReportEventAndCheckComponent(
      Component::kUnknownComponent,
      DlpPolicyEventDestination_Component_UNDEFINED_COMPONENT, 6u);
  EXPECT_EQ(manager_->events_reported(), 7u);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(DlpReportingManagerTest, ReportEventWithoutNameAndRuleId) {
  manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kPrinting,
                        Rule::Level::kBlock, std::string(), std::string());

  EXPECT_EQ(manager_->events_reported(), 1u);
  EXPECT_EQ(events_.size(), 1u);
  EXPECT_EQ(events_[0].source().url(), kCompanyUrl);
  EXPECT_FALSE(events_[0].has_destination());
  EXPECT_EQ(events_[0].restriction(), DlpPolicyEvent_Restriction_PRINTING);
  EXPECT_EQ(events_[0].mode(), DlpPolicyEvent_Mode_BLOCK);
  EXPECT_EQ(events_[0].triggered_rule_name(), "");
  EXPECT_EQ(events_[0].triggered_rule_id(), "");
}

TEST_F(DlpReportingManagerTest, MetricsReported) {
  base::HistogramTester histogram_tester;
  manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kPrinting,
                        Rule::Level::kBlock, kRuleName, kRuleId);
  manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kScreenshot,
                        Rule::Level::kReport, kRuleName, kRuleId);
  manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kUnknownRestriction,
                        Rule::Level::kWarn, kRuleName, kRuleId);

  EXPECT_EQ(manager_->events_reported(), 3u);
  EXPECT_EQ(events_.size(), 3u);
  histogram_tester.ExpectUniqueSample(
      GetDlpHistogramPrefix() +
          dlp::kReportedEventStatus,
      reporting::error::Code::OK, 3);
  histogram_tester.ExpectUniqueSample(
      GetDlpHistogramPrefix() +
          dlp::kReportedBlockLevelRestriction,
      Rule::Restriction::kPrinting, 1);
  histogram_tester.ExpectUniqueSample(
      GetDlpHistogramPrefix() +
          dlp::kReportedReportLevelRestriction,
      Rule::Restriction::kScreenshot, 1);
  histogram_tester.ExpectUniqueSample(
      GetDlpHistogramPrefix() +
          dlp::kReportedWarnLevelRestriction,
      Rule::Restriction::kUnknownRestriction, 1);
}

#if BUILDFLAG(IS_CHROMEOS)
class DlpReportingManagerUserTypeTest : public DlpReportingManagerTest {
 protected:
  void SetUp() override {
    DlpReportingManagerTest::SetUp();
    user_session_test_environment_ =
        std::make_unique<ash::test::UserSessionTestEnvironment>(
            TestingBrowserProcess::GetGlobal()->local_state());
  }

  void TearDown() override {
    user_session_test_environment_.reset();
    DlpReportingManagerTest::TearDown();
  }

  // Logs in the `user`, reports an event, and checks the user type in
  // the event.
  void LogInAndCheckUserType(const user_manager::User* user,
                             DlpPolicyEvent_UserType expected_user_type) {
    CHECK(user);
    user_session_test_environment_->LogIn(user->GetAccountId());
    manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kPrinting,
                          Rule::Level::kBlock, kRuleName, kRuleId);
    ASSERT_EQ(events_.size(), 1u);
    EXPECT_EQ(events_[0].user_type(), expected_user_type);
    EXPECT_EQ(manager_->events_reported(), 1u);
  }

  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
};

TEST_F(DlpReportingManagerUserTypeTest, Regular) {
  LogInAndCheckUserType(user_session_test_environment_->AddRegularUser(
                            AccountId::FromUserEmailGaiaId(
                                "user@example.com", GaiaId("fake-gaia-id"))),
                        DlpPolicyEvent_UserType_REGULAR);
}

TEST_F(DlpReportingManagerUserTypeTest, ManagedGuestSession) {
  LogInAndCheckUserType(
      user_session_test_environment_->AddPublicAccountUser(
          policy::GenerateDeviceLocalAccountUserId(
              "managed-guest-session",
              policy::DeviceLocalAccountType::kPublicSession)),
      DlpPolicyEvent_UserType_MANAGED_GUEST);
}

TEST_F(DlpReportingManagerUserTypeTest, KioskChromeApp) {
  LogInAndCheckUserType(
      user_session_test_environment_->AddKioskChromeAppUser(
          policy::GenerateDeviceLocalAccountUserId(
              "kiosk", policy::DeviceLocalAccountType::kKioskApp)),
      DlpPolicyEvent_UserType_KIOSK);
}

TEST_F(DlpReportingManagerUserTypeTest, KioskWebApp) {
  LogInAndCheckUserType(
      user_session_test_environment_->AddKioskWebAppUser(
          policy::GenerateDeviceLocalAccountUserId(
              "web-kiosk", policy::DeviceLocalAccountType::kWebKioskApp)),
      DlpPolicyEvent_UserType_KIOSK);
}

TEST_F(DlpReportingManagerUserTypeTest, Guest) {
  LogInAndCheckUserType(user_session_test_environment_->AddGuestUser(),
                        DlpPolicyEvent_UserType_UNDEFINED_USER_TYPE);
}

TEST_F(DlpReportingManagerUserTypeTest, Child) {
  LogInAndCheckUserType(user_session_test_environment_->AddChildUser(
                            AccountId::FromUserEmailGaiaId(
                                "child@example.com", GaiaId("fake-gaia-id"))),
                        DlpPolicyEvent_UserType_UNDEFINED_USER_TYPE);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(DlpReportingManagerTest, CreateEventWithUnknownRestriction) {
  DlpPolicyEvent event =
      CreateDlpPolicyEvent(kCompanyUrl, Rule::Restriction::kUnknownRestriction,
                           kRuleName, kRuleId, Rule::Level::kNotSet);
  EXPECT_EQ(event.source().url(), kCompanyUrl);
  EXPECT_FALSE(event.has_destination());
  EXPECT_EQ(event.restriction(),
            DlpPolicyEvent_Restriction_UNDEFINED_RESTRICTION);
  EXPECT_EQ(event.mode(), DlpPolicyEvent_Mode_UNDEFINED_MODE);
}

TEST_F(DlpReportingManagerTest, CreateEventForFilesRestriction) {
  auto event_builder = DlpPolicyEventBuilder::Event(
      kCompanyUrl, kRuleName, kRuleId, Rule::Restriction::kFiles,
      Rule::Level::kAllow);
  event_builder->SetContentName(kFilename);

  DlpPolicyEvent event = event_builder->Create();

  EXPECT_EQ(event.source().url(), kCompanyUrl);
  EXPECT_FALSE(event.has_destination());
  EXPECT_EQ(event.restriction(), DlpPolicyEvent_Restriction_FILES);
  EXPECT_EQ(event.mode(), DlpPolicyEvent_Mode_UNDEFINED_MODE);
  EXPECT_EQ(event.content_name(), kFilename);
  EXPECT_EQ(event.triggered_rule_name(), kRuleName);
  EXPECT_EQ(event.triggered_rule_id(), kRuleId);
}

TEST_F(DlpReportingManagerTest, CreateEventWithEmptyRuleMetadata) {
  auto event_builder = DlpPolicyEventBuilder::Event(
      kCompanyUrl, std::string(), std::string(), Rule::Restriction::kPrinting,
      Rule::Level::kBlock);

  DlpPolicyEvent event = event_builder->Create();
  EXPECT_EQ(event.source().url(), kCompanyUrl);
  EXPECT_EQ(event.mode(), DlpPolicyEvent_Mode_BLOCK);
  EXPECT_EQ(event.triggered_rule_name(), "");
  EXPECT_EQ(event.triggered_rule_id(), "");
}

TEST_F(DlpReportingManagerTest, Timestamp) {
  const base::Time lower_bound = base::Time::Now();

  DlpPolicyEvent event =
      CreateDlpPolicyEvent(kCompanyUrl, Rule::Restriction::kPrinting, kRuleName,
                           kRuleId, Rule::Level::kBlock);

  const base::TimeDelta time_since_epoch =
      base::Microseconds(event.timestamp_micro());
  const base::Time upper_bound = base::Time::Now();

  EXPECT_GE(base::Time::UnixEpoch() + time_since_epoch, lower_bound);
  EXPECT_LE(base::Time::UnixEpoch() + time_since_epoch, upper_bound);
}

TEST_F(DlpReportingManagerTest, ReportEventError) {
  auto report_queue =
      std::unique_ptr<::reporting::ReportQueue, base::OnTaskRunnerDeleter>(
          nullptr, base::OnTaskRunnerDeleter(
                       base::ThreadPool::CreateSequencedTaskRunner({})));
  manager_->SetReportQueueForTest(std::move(report_queue));

  manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kPrinting,
                        Rule::Level::kBlock, kRuleName, kRuleId);
  EXPECT_EQ(manager_->events_reported(), 0u);
  EXPECT_EQ(events_.size(), 0u);
}

TEST_F(DlpReportingManagerTest, OnEventEnqueuedError) {
  base::HistogramTester histogram_tester;

  auto report_queue =
      std::unique_ptr<::reporting::MockReportQueue, base::OnTaskRunnerDeleter>(
          new ::reporting::MockReportQueue(),
          base::OnTaskRunnerDeleter(
              base::ThreadPool::CreateSequencedTaskRunner({})));

  EXPECT_CALL(*report_queue.get(), AddRecord)
      .WillRepeatedly(testing::WithArgs<2>(
          [](::reporting::ReportQueue::EnqueueCallback callback) {
            std::move(callback).Run(
                ::reporting::Status(::reporting::error::UNKNOWN, "mock"));
          }));

  manager_->SetReportQueueForTest(std::move(report_queue));

  manager_->ReportEvent(kCompanyUrl, Rule::Restriction::kPrinting,
                        Rule::Level::kBlock, kRuleName, kRuleId);

  EXPECT_EQ(manager_->events_reported(), 1u);
  EXPECT_EQ(events_.size(), 0u);
  histogram_tester.ExpectUniqueSample(GetDlpHistogramPrefix() + dlp::kReportedEventStatus,
      reporting::error::UNKNOWN, 1);
}

TEST_F(DlpReportingManagerTest, ReportLongEvent) {
  const std::string rand_source_url = std::string(64 * 1024, 'a');
  const std::string rand_destination_url = std::string(64 * 1024, 'b');

  manager_->ReportEvent(rand_source_url, rand_destination_url,
                        Rule::Restriction::kPrinting, Rule::Level::kBlock,
                        kRuleName, kRuleId);

  EXPECT_EQ(manager_->events_reported(), 1u);
  EXPECT_EQ(events_.size(), 1u);
  EXPECT_NE(events_[0].source().url(), rand_source_url);
  EXPECT_EQ(events_[0].source().url().length(), 32u * 1024u);
  EXPECT_NE(events_[0].destination().url(), rand_destination_url);
  EXPECT_EQ(events_[0].destination().url().length(), 32u * 1024u);
  EXPECT_EQ(events_[0].restriction(), DlpPolicyEvent_Restriction_PRINTING);
  EXPECT_EQ(events_[0].mode(), DlpPolicyEvent_Mode_BLOCK);
  EXPECT_EQ(events_[0].triggered_rule_name(), kRuleName);
  EXPECT_EQ(events_[0].triggered_rule_id(), kRuleId);
}

TEST_F(DlpReportingManagerTest,
       ReportEventStripsCredentialsFromSourceAndDestination) {
  manager_->ReportEvent(
      "https://alice:secret@source.example.com/path/report.pdf?q=1#frag",
      "https://bob:pass@dest.example.com/upload", Rule::Restriction::kFiles,
      Rule::Level::kBlock, kRuleName, kRuleId);

  ASSERT_EQ(events_.size(), 1u);
  EXPECT_EQ(events_[0].source().url(),
            "https://source.example.com/path/report.pdf?q=1#frag");
  EXPECT_EQ(events_[0].destination().url(), "https://dest.example.com/upload");

  std::unique_ptr<DlpPolicyEventBuilder> warning_proceeded =
      DlpPolicyEventBuilder::WarningProceededEvent(
          "https://onlyuser@source.example.com/file", kRuleName, kRuleId,
          Rule::Restriction::kFiles);
  warning_proceeded->SetDestinationUrl("https://:onlypass@dest.example.com/");
  DlpPolicyEvent warn_event = warning_proceeded->Create();
  EXPECT_EQ(warn_event.source().url(), "https://source.example.com/file");
  EXPECT_EQ(warn_event.destination().url(), "https://dest.example.com/");

  DlpPolicyEvent blob_event = CreateDlpPolicyEvent(
      "blob:https://alice:secret@source.example.com/uuid",
      "filesystem:https://bob:pass@dest.example.com/temporary/file",
      Rule::Restriction::kFiles, kRuleName, kRuleId, Rule::Level::kReport);
  EXPECT_EQ(blob_event.source().url(), "https://source.example.com/");
  EXPECT_EQ(blob_event.destination().url(),
            "filesystem:https://dest.example.com/temporary/file");
}

TEST_F(DlpReportingManagerTest, ReportEventPreservesPatternsAndCleanUrls) {
  DlpPolicyEvent pattern_event =
      CreateDlpPolicyEvent(kCompanyUrl, "*", Rule::Restriction::kClipboard,
                           kRuleName, kRuleId, Rule::Level::kBlock);
  EXPECT_EQ(pattern_event.source().url(), kCompanyUrl);
  EXPECT_EQ(pattern_event.destination().url(), "*");

  DlpPolicyEvent clean_url_event = CreateDlpPolicyEvent(
      "https://source.example.com", "", Rule::Restriction::kFiles, kRuleName,
      kRuleId, Rule::Level::kReport);
  EXPECT_EQ(clean_url_event.source().url(), "https://source.example.com");
  EXPECT_EQ(clean_url_event.destination().url(), "");

  DlpPolicyEvent clean_blob_event = CreateDlpPolicyEvent(
      "blob:https://source.example.com/uuid",
      "blob:null/12345678-1234-1234-1234-1234567890ab",
      Rule::Restriction::kFiles, kRuleName, kRuleId, Rule::Level::kReport);
  EXPECT_EQ(clean_blob_event.source().url(),
            "blob:https://source.example.com/uuid");
  EXPECT_EQ(clean_blob_event.destination().url(),
            "blob:null/12345678-1234-1234-1234-1234567890ab");
}

TEST_F(DlpReportingManagerTest,
       ReportLongEventStripsCredentialsBeforeTruncate) {
  const std::string long_path(64 * 1024, 'x');
  const std::string src_url =
      "https://alice:secret@source.example.com/" + long_path;
  const std::string dst_url = "https://bob:pass@dest.example.com/" + long_path;

  manager_->ReportEvent(src_url, dst_url, Rule::Restriction::kFiles,
                        Rule::Level::kBlock, kRuleName, kRuleId);

  ASSERT_EQ(events_.size(), 1u);
  EXPECT_EQ(events_[0].source().url().length(), 32u * 1024u);
  EXPECT_TRUE(
      events_[0].source().url().starts_with("https://source.example.com/"));
  EXPECT_EQ(events_[0].source().url().find("secret"), std::string::npos);
  EXPECT_EQ(events_[0].destination().url().length(), 32u * 1024u);
  EXPECT_TRUE(
      events_[0].destination().url().starts_with("https://dest.example.com/"));
  EXPECT_EQ(events_[0].destination().url().find("pass"), std::string::npos);
}

}  // namespace data_controls
