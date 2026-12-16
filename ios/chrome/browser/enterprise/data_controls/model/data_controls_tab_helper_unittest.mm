// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "base/functional/callback_helpers.h"
#import "base/json/json_reader.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/enterprise/browser/controller/fake_browser_dm_token_storage.h"
#import "components/enterprise/common/proto/connectors.pb.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_service.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#import "components/enterprise/connectors/core/common.h"
#import "components/enterprise/connectors/core/connectors_prefs.h"
#import "components/enterprise/connectors/core/reporting_event_router.h"
#import "components/enterprise/data_controls/core/browser/features.h"
#import "components/enterprise/data_controls/core/browser/prefs.h"
#import "components/enterprise/data_controls/core/browser/test_utils.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/strings/grit/components_strings.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_content_analysis_controller.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_protection_metrics.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/test/test_clipboard_request_handler_ios.h"
#import "ios/chrome/browser/enterprise/common/test/mock_reporting_event_router.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_realtime_reporting_client.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_realtime_reporting_client_factory.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_metrics.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_test_utils.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_alert_dialog_overlay.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/spinning_overlay_request_config.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/enterprise_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/signin/model/signin_test_util.h"
#import "ios/chrome/test/fakes/fake_enterprise_commands_handler.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/components/enterprise/analysis/features.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"
#import "url/origin.h"

using enterprise::DialogType;
using enterprise::GetWarningDialog;
using enterprise::WarningDialog;
using ::testing::_;

namespace data_controls {

namespace {
// Test URLs used to set up rules.
const char kDataControlsBlockedUrl[] = "https://block.com";
const char kAllowedUrl[] = "https://allow.com";
const char kWarnUrl[] = "https://warn.com";
const char kReportUrl[] = "https://report.com";
const char kOtherUrl[] = "https://other.com";
const char kFakeDmToken[] = "fake-dm-token";
const char kFakeClientId[] = "fake-client-id";
inline constexpr std::u16string_view kOrganizationDomain = u"google.com";

}  // namespace

// Unit tests for DataControlsTabHelper.
//
// TODO(crbug.com/594803648): Refactor and move the Paste Protection tests since
// this test file is getting too large
class DataControlsTabHelperTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(
        enterprise_connectors::IOSReportingEventRouterFactory::GetInstance(),
        base::BindOnce(
            &MockReportingEventRouter::BuildMockReportingEventRouter));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    reporting_router_ = static_cast<MockReportingEventRouter*>(
        enterprise_connectors::IOSReportingEventRouterFactory::GetForProfile(
            profile_.get()));
    web_state_ = std::make_unique<web::FakeWebState>();
    web_state_->SetBrowserState(profile_);
    // Mark `web_state_` visible so `ShowPasteSpinner()` does not invalidate
    // pastes when `MOCK_TIME` auto-advances past `kSpinnerOverlayDelay` while
    // `GetGeneralPasteboard()` runs on the thread pool.
    web_state_->WasShown();
    OverlayRequestQueue::CreateForWebState(web_state_.get());
    DataControlsTabHelper::CreateForWebState(web_state_.get());
  }

  void TearDown() override {
    enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
    web_state_.reset();
    DataControlsPasteboardManager::GetInstance()->ResetForTesting();
    PlatformTest::TearDown();
  }

  DataControlsTabHelper* tab_helper() {
    return DataControlsTabHelper::FromWebState(web_state_.get());
  }

  bool ShouldAllowCopy(DataControlsTabHelper* tab_helper) {
    base::RunLoop run_loop;
    bool result;
    tab_helper->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
      result = allowed;
      run_loop.Quit();
    }));
    run_loop.Run();
    return result;
  }

  bool ShouldAllowPaste(DataControlsTabHelper* tab_helper) {
    base::RunLoop run_loop;
    bool result;
    tab_helper->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
      result = allowed;
      run_loop.Quit();
    }));
    run_loop.Run();
    return result;
  }

  void SetUpMockClipboardRequestHandlerToTriggerPasteboardChange() {
    enterprise_connectors::SetMockClipboardRequestHandlerWithClosureForTesting(
        enterprise_connectors::TriggeredRule::WARN,
        base::BindRepeating(
            [](DataControlsTabHelper* tab_helper) {
              // Manually invoke the observer to simulate synchronous
              // notification, guaranteeing it hits the
              // `kWaitingScanDecision` state.
              tab_helper->OnPasteboardContentChanged();
            },
            tab_helper()));
  }

  void SetCopyFromOsClipboardBlockRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                          "sources": {
                            "os_clipboard": true
                          },
                          "restrictions": [
                            {"class": "CLIPBOARD", "level": "BLOCK"}
                          ]
                        })"},
                    /*machine_scope=*/false);
  }

  void SetCopyAllowRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "sources": {
                          "urls": ["allow.com"]
                        },
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "ALLOW"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetCopyWarnRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "sources": {
                          "urls": ["warn.com"]
                        },
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "WARN"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetCopyReportRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "sources": {
                          "urls": ["report.com"]
                        },
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "REPORT"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteBlockRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "destinations": {
                          "urls": ["block.com"]
                        },
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "BLOCK"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteAllowRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "destinations": {
                          "urls": ["allow.com"]
                        },
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "ALLOW"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteBlockForSourceRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "and": [
                              {
                                "destinations": {
                                  "urls": [
                                    "allow.com"
                                  ]
                                }
                              },
                              {
                                "sources": {
                                  "urls": [
                                    "other.com"
                                  ]
                                }
                              }
                            ],
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "BLOCK"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteAllowForSourceRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                          "and": [
                                {
                                  "destinations": {
                                    "urls": [
                                      "allow.com"
                                    ]
                                  }
                                },
                                {
                                  "sources": {
                                    "urls": [
                                      "other.com"
                                    ]
                                  }
                                }
                              ],
                          "restrictions": [
                            {"class": "CLIPBOARD", "level": "ALLOW"}
                          ]
                        })"});
  }

  void SetPasteWarnRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "destinations": {
                          "urls": ["warn.com"]
                        },
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "WARN"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteBlockFromIncognitoRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "and": [
                          {
                            "destinations": {
                              "urls": [
                                "block.com"
                              ]
                            }
                          },
                          {
                            "sources": {
                              "incognito": true
                            }
                          }
                        ],
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "BLOCK"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteBlockFromOtherProfileRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "and": [
                          {
                            "destinations": {
                              "urls": [
                                "block.com"
                              ]
                            }
                          },
                          {
                            "sources": {
                              "other_profile": true
                            }
                          }
                        ],
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "BLOCK"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteBlockFromOSClipboardRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                        "and": [
                          {
                            "destinations": {
                              "urls": [
                                "block.com"
                              ]
                            }
                          },
                          {
                            "sources": {
                              "os_clipboard": true
                            }
                          }
                        ],
                        "restrictions": [
                          {"class": "CLIPBOARD", "level": "BLOCK"}
                        ]
                      })"},
                    /*machine_scope=*/false);
  }

  void SetPasteBlockToOSClipboardRule() {
    SetDataControls(profile_->GetPrefs(), {R"({
                          "and": [
                            {
                              "sources": {
                                "urls": [
                                  "block.com"
                                ]
                              }
                            },
                            {
                              "destinations": {
                                "os_clipboard": true
                              }
                            }
                          ],
                          "restrictions": [
                            {"class": "CLIPBOARD", "level": "BLOCK"}
                          ]
                        })"});
  }

  void SetBulkDataEntryRule(PrefService* prefs = nullptr) {
    PrefService* pref_service = prefs ? prefs : profile_->GetPrefs();
    pref_service->Set(
        enterprise_connectors::AnalysisConnectorPref(
            enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY),
        *base::JSONReader::Read(R"([
            {
              "service_provider": "google",
              "enable": [
                {"url_list": ["*"], "tags": ["dlp"]}
              ]
            }
          ])",
                                base::JSON_PARSE_CHROMIUM_EXTENSIONS));
    pref_service->SetInteger(
        enterprise_connectors::AnalysisConnectorScopePref(
            enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY),
        policy::POLICY_SCOPE_MACHINE);
  }

  void SetAuditOnlyBulkDataEntryRule(PrefService* prefs = nullptr) {
    PrefService* pref_service = prefs ? prefs : profile_->GetPrefs();
    pref_service->Set(
        enterprise_connectors::AnalysisConnectorPref(
            enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY),
        *base::JSONReader::Read(R"([
            {
              "service_provider": "google",
              "enable": [
                {"url_list": ["*"], "tags": ["dlp"]}
              ],
              "block_until_verdict": 0
            }
          ])",
                                base::JSON_PARSE_CHROMIUM_EXTENSIONS));
    pref_service->SetInteger(
        enterprise_connectors::AnalysisConnectorScopePref(
            enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY),
        policy::POLICY_SCOPE_MACHINE);
  }

  void SetUpMockClipboardRequestHandlerWithDelay(
      base::TimeDelta delay,
      enterprise_connectors::TriggeredRule::Action action =
          enterprise_connectors::TriggeredRule::ACTION_UNSPECIFIED) {
    enterprise_connectors::SetMockClipboardRequestHandlerWithDelayForTesting(
        delay, action);
  }

  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList feature_list_;
  base::HistogramTester histogram_tester_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  raw_ptr<MockReportingEventRouter> reporting_router_;
  std::unique_ptr<web::FakeWebState> web_state_;
};

// Tests that copy is allowed by default when no rules are set.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_Default) {
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kNotSet, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
}

// Tests that copy is blocked when a "BLOCK" rule matches the page URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_Blocked) {
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  id snackbar_handler = OCMStrictProtocolMock(@protocol(SnackbarCommands));
  OCMExpect([snackbar_handler
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                             SnackbarMessage*
                                                                 obj) {
        return [obj.title
            isEqualToString:l10n_util::GetNSString(
                                IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)];
      }]]);
  tab_helper()->SetSnackbarHandler(snackbar_handler);
  EXPECT_CALL(*reporting_router_, ReportCopy(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kBlock, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
  EXPECT_OCMOCK_VERIFY(snackbar_handler);
}

// Tests that copy is blocked when a "BLOCK" rule matches the page URL and
// the snackbar message is correct when the organization domain is not empty.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_Blocked_WithDomain) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_),
      "user@" + base::UTF16ToUTF8(kOrganizationDomain),
      signin::ConsentLevel::kSignin);
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  id snackbar_handler = OCMStrictProtocolMock(@protocol(SnackbarCommands));
  OCMExpect([snackbar_handler
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                             SnackbarMessage*
                                                                 obj) {
        return [obj.title
            isEqualToString:l10n_util::GetNSStringF(
                                IDS_DATA_CONTROLS_BLOCKED_LABEL_WITH_DOMAIN,
                                std::u16string(kOrganizationDomain))];
      }]]);
  tab_helper()->SetSnackbarHandler(snackbar_handler);
  EXPECT_CALL(*reporting_router_, ReportCopy(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kBlock, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
  EXPECT_OCMOCK_VERIFY(snackbar_handler);
}

// Tests that copy is allowed when an "ALLOW" rule matches the page URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_Allowed) {
  SetCopyAllowRule();
  web_state_->SetCurrentURL(GURL(kAllowedUrl));
  EXPECT_CALL(*reporting_router_, ReportCopy(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kAllow, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
}

// Tests that copy is blocked when a "WARN" rule matches the page URL and the
// user does not bypass the warning.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_Warn_NotBypassed) {
  SetCopyWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportCopy(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kWarn, 1);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyClipboardWarningBypassedHistogram,
        FALSE, 1);
    run_loop.Quit();
  }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardCopyWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_COPY_WARN_TITLE)]);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSString(IDS_DATA_CONTROLS_WARNED_LABEL)]);
  EXPECT_TRUE([dialog.ok_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_COPY_WARN_CONTINUE_BUTTON)]);
  EXPECT_TRUE([dialog.cancel_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_COPY_WARN_CANCEL_BUTTON)]);
  std::move(handler->_callback).Run(false);
  run_loop.Run();
}

// Tests that copy is allowed when a "WARN" rule matches the page URL and the
// user bypasses the warning.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_Warn_Bypassed) {
  SetCopyWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportCopyWarningBypassed(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kWarn, 1);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyClipboardWarningBypassedHistogram,
        TRUE, 1);
    run_loop.Quit();
  }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardCopyWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_COPY_WARN_TITLE)]);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSString(IDS_DATA_CONTROLS_WARNED_LABEL)]);
  EXPECT_TRUE([dialog.ok_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_COPY_WARN_CONTINUE_BUTTON)]);
  EXPECT_TRUE([dialog.cancel_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_COPY_WARN_CANCEL_BUTTON)]);
  std::move(handler->_callback).Run(true);
  run_loop.Run();
}

// Tests that copy is allowed when a "WARN" rule matches the page URL, the
// user bypasses the warning, and the warning dialog is correct when the
// organization domain is not empty.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_Warn_Bypassed_WithDomain) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_),
      "user@" + base::UTF16ToUTF8(kOrganizationDomain),
      signin::ConsentLevel::kSignin);
  SetCopyWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportCopyWarningBypassed(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kWarn, 1);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyClipboardWarningBypassedHistogram,
        TRUE, 1);
    run_loop.Quit();
  }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardCopyWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_COPY_WARN_TITLE)]);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSStringF(
                          IDS_DATA_CONTROLS_WARNED_LABEL_WITH_DOMAIN,
                          std::u16string(kOrganizationDomain))]);
  EXPECT_TRUE([dialog.ok_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_COPY_WARN_CONTINUE_BUTTON)]);
  EXPECT_TRUE([dialog.cancel_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_COPY_WARN_CANCEL_BUTTON)]);
  std::move(handler->_callback).Run(true);
  run_loop.Run();
}

// Tests that copy is allowed from a URL that doesn't match any rules.
TEST_F(DataControlsTabHelperTest, ShouldAllowCopy_OtherUrl) {
  SetCopyBlockRule(profile_->GetPrefs());
  // The blocking rule is set for `kDataControlsBlockedUrl`, so it shouldn't
  // apply to `kOtherUrl`.
  web_state_->SetCurrentURL(GURL(kOtherUrl));
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCopy(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
        Rule::Level::kNotSet, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
}

// Tests that paste is allowed by default.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Default) {
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kNotSet, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
}

// Tests that paste is blocked when a "BLOCK" rule matches the page URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Blocked) {
  SetPasteBlockRule();
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  id snackbar_handler = OCMStrictProtocolMock(@protocol(SnackbarCommands));
  OCMExpect([snackbar_handler
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                             SnackbarMessage*
                                                                 obj) {
        return [obj.title
            isEqualToString:l10n_util::GetNSString(
                                IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)];
      }]]);
  tab_helper()->SetSnackbarHandler(snackbar_handler);
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kBlock, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
  EXPECT_OCMOCK_VERIFY(snackbar_handler);
}

// Tests that paste is allowed when an "ALLOW" rule matches the page URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Allowed) {
  SetPasteAllowRule();
  web_state_->SetCurrentURL(GURL(kAllowedUrl));
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kAllow, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
}

// Tests that paste is blocked when a "BLOCK" rule matches the page URL and
// the snackbar message is correct when the organization domain is not empty.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Blocked_WithDomain) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_),
      "user@" + base::UTF16ToUTF8(kOrganizationDomain),
      signin::ConsentLevel::kSignin);
  SetPasteBlockRule();
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  id snackbar_handler = OCMStrictProtocolMock(@protocol(SnackbarCommands));
  OCMExpect([snackbar_handler
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                             SnackbarMessage*
                                                                 obj) {
        return [obj.title
            isEqualToString:l10n_util::GetNSStringF(
                                IDS_DATA_CONTROLS_BLOCKED_LABEL_WITH_DOMAIN,
                                std::u16string(kOrganizationDomain))];
      }]]);
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  tab_helper()->SetSnackbarHandler(snackbar_handler);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kBlock, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
  EXPECT_OCMOCK_VERIFY(snackbar_handler);
}

// Tests that paste is blocked when a "WARN" rule matches the page URL and the
// user does not bypass the warning.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Warn_NotBypassed) {
  SetPasteWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kWarn, 1);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteClipboardWarningBypassedHistogram,
        FALSE, 1);
    run_loop.Quit();
  }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardPasteWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_PASTE_WARN_TITLE)]);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSString(IDS_DATA_CONTROLS_WARNED_LABEL)]);
  EXPECT_TRUE([dialog.ok_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CONTINUE_BUTTON)]);
  EXPECT_TRUE([dialog.cancel_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CANCEL_BUTTON)]);
  std::move(handler->_callback).Run(false);
  run_loop.Run();
}

// Tests that paste is allowed when a "WARN" rule matches the page URL and the
// user bypasses the warning.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Warn_Bypassed) {
  SetPasteWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kWarn, 1);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteClipboardWarningBypassedHistogram,
        TRUE, 1);
    run_loop.Quit();
  }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardPasteWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_PASTE_WARN_TITLE)]);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSString(IDS_DATA_CONTROLS_WARNED_LABEL)]);
  EXPECT_TRUE([dialog.ok_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CONTINUE_BUTTON)]);
  EXPECT_TRUE([dialog.cancel_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CANCEL_BUTTON)]);
  std::move(handler->_callback).Run(true);
  run_loop.Run();
}

// Tests that paste is allowed when a "WARN" rule matches the page URL, the
// user bypasses the warning, and the warning dialog is correct when the
// organization domain is not empty.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Warn_Bypassed_WithDomain) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_),
      "user@" + base::UTF16ToUTF8(kOrganizationDomain),
      signin::ConsentLevel::kSignin);
  SetPasteWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kWarn, 1);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteClipboardWarningBypassedHistogram,
        TRUE, 1);
    run_loop.Quit();
  }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardPasteWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_PASTE_WARN_TITLE)]);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSStringF(
                          IDS_DATA_CONTROLS_WARNED_LABEL_WITH_DOMAIN,
                          std::u16string(kOrganizationDomain))]);
  EXPECT_TRUE([dialog.ok_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CONTINUE_BUTTON)]);
  EXPECT_TRUE([dialog.cancel_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CANCEL_BUTTON)]);
  std::move(handler->_callback).Run(true);
  run_loop.Run();
}

// Tests that paste is allowed to a URL that doesn't match any rules.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_OtherUrl) {
  SetPasteBlockRule();
  web_state_->SetCurrentURL(GURL(kOtherUrl));
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_TRUE(allowed);
    histogram_tester_.ExpectUniqueSample(
        kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
        Rule::Level::kNotSet, 1);
    run_loop.Quit();
  }));
  run_loop.Run();
}

// Tests that paste is blocked when a rule blocks pasting from a specific
// source URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BlockedForSource) {
  // Set a rule to block copying from other.com and pasting into allow.com.
  SetPasteBlockForSourceRule();

  // Simulate copying from other.com.
  web_state_->SetCurrentURL(GURL(kOtherUrl));
  EXPECT_TRUE(ShouldAllowCopy(tab_helper()));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
      Rule::Level::kNotSet, 1);

  UIPasteboard.generalPasteboard.string = @"copied content";

  EXPECT_TRUE(WaitForKnownPasteboardSource());

  // Simulate pasting to allow.com
  web_state_->SetCurrentURL(GURL(kAllowedUrl));
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  EXPECT_FALSE(ShouldAllowPaste(tab_helper()));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
      Rule::Level::kBlock, 1);
}

// Tests that paste is blocked when a rule is set to block pasting from an
// incognito profile to a specific destination.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BlockedFromIncognito) {
  SetPasteBlockFromIncognitoRule();

  // Get the incognito profile.
  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();
  auto incognito_web_state = std::make_unique<web::FakeWebState>();
  incognito_web_state->SetBrowserState(incognito_profile);
  OverlayRequestQueue::CreateForWebState(incognito_web_state.get());
  DataControlsTabHelper::CreateForWebState(incognito_web_state.get());
  DataControlsTabHelper* incognito_tab_helper =
      DataControlsTabHelper::FromWebState(incognito_web_state.get());

  // Simulate copying from the incognito profile.
  incognito_web_state->SetCurrentURL(GURL(kOtherUrl));
  EXPECT_TRUE(ShouldAllowCopy(incognito_tab_helper));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
      Rule::Level::kNotSet, 1);

  UIPasteboard.generalPasteboard.string = @"copied content";

  EXPECT_TRUE(WaitForKnownPasteboardSource());

  // Simulate pasting to kDataControlsBlockedUrl in the non-incognito profile.
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  EXPECT_FALSE(ShouldAllowPaste(tab_helper()));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
      Rule::Level::kBlock, 1);
}

// Tests that paste is blocked when a rule is set to block pasting from another
// profile to a specific destination.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BlockedFromOtherProfile) {
  SetPasteBlockFromOtherProfileRule();

  // Create a second profile.
  ProfileIOS* source_profile = AddManagedProfileWithBuilder(
      profile_manager_, [FakeSystemIdentity fakeManagedIdentity]);
  auto source_web_state = std::make_unique<web::FakeWebState>();
  source_web_state->SetBrowserState(source_profile);
  OverlayRequestQueue::CreateForWebState(source_web_state.get());
  DataControlsTabHelper::CreateForWebState(source_web_state.get());
  DataControlsTabHelper* source_tab_helper =
      DataControlsTabHelper::FromWebState(source_web_state.get());

  // Simulate copying from the second profile.
  source_web_state->SetCurrentURL(GURL(kOtherUrl));
  EXPECT_TRUE(ShouldAllowCopy(source_tab_helper));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
      Rule::Level::kNotSet, 1);

  UIPasteboard.generalPasteboard.string = @"copied content";

  EXPECT_TRUE(WaitForKnownPasteboardSource());

  // Simulate pasting to kDataControlsBlockedUrl in the primary profile.
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  EXPECT_FALSE(ShouldAllowPaste(tab_helper()));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
      Rule::Level::kBlock, 1);
}

// Tests that paste is blocked when a rule is set to block pasting from the OS
// clipboard to a specific destination.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BlockedFromOSClipboard) {
  SetPasteBlockFromOSClipboardRule();

  // Simulate pasting to kDataControlsBlockedUrl.
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);
  EXPECT_FALSE(ShouldAllowPaste(tab_helper()));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
      Rule::Level::kBlock, 1);
}

// Tests that, for content that is not allowed on the OS clipboard, the content
// is replaced with a placeholder, then temporarily restored for a paste to an
// allowed destination, and then replaced with the placeholder again once the
// paste is complete.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BlockedToOSClipboard) {
  SetPasteBlockToOSClipboardRule();

  // Simulate copying from block.com.
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  ASSERT_TRUE(ShouldAllowCopy(tab_helper()));
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardCopyVerdictHistogram,
      Rule::Level::kNotSet, 1);

  NSString* copied_content = @"copied content";
  UIPasteboard.generalPasteboard.string = copied_content;

  // Wait for the source to be available, as it is only available once the
  // content is replaced with the placeholder.
  ASSERT_TRUE(WaitForKnownPasteboardSource());

  NSString* expected_placeholder = l10n_util::GetNSString(
      IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE);

  ASSERT_NSEQ(expected_placeholder, UIPasteboard.generalPasteboard.string);

  // Simulate pasting to allow.com
  web_state_->SetCurrentURL(GURL(kAllowedUrl));
  ASSERT_TRUE(ShouldAllowPaste(tab_helper()));

  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
      Rule::Level::kNotSet, 1);

  ASSERT_TRUE(WaitForKnownPasteboardSource());

  // Original content should be restored to the pasteboard.
  ASSERT_NSEQ(UIPasteboard.generalPasteboard.string, copied_content);

  // Once pasting is done the placeholder should be restored.
  tab_helper()->DidFinishClipboardRead();

  ASSERT_TRUE(WaitForStringInPasteboard(expected_placeholder));
}

// Tests that paste is blocked if the page URL changes (navigated away) before
// the paste decision is finalized.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BlockFromNavigatedAway) {
  SetPasteWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));

  // Change the page URL to simulate navigating away before the user responds.
  web_state_->SetCurrentURL(GURL(kOtherUrl));

  std::move(handler->_callback).Run(true);
  EXPECT_FALSE(future.Get());
}

// Tests that cut is blocked when a "BLOCK" rule matches the page URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowCut) {
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  id snackbar_handler = OCMStrictProtocolMock(@protocol(SnackbarCommands));
  OCMExpect([snackbar_handler
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                             SnackbarMessage*
                                                                 obj) {
        return [obj.title
            isEqualToString:l10n_util::GetNSString(
                                IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)];
      }]]);
  tab_helper()->SetSnackbarHandler(snackbar_handler);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowCut(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    run_loop.Quit();
  }));
  run_loop.Run();
  EXPECT_OCMOCK_VERIFY(snackbar_handler);
}

// Tests that share is allowed by default.
TEST_F(DataControlsTabHelperTest, ShouldAllowShareSync_Default) {
  EXPECT_TRUE(tab_helper()->ShouldAllowShare());
}

// Tests that share is blocked when a "BLOCK" rule matches the page URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowShareSync_Blocked) {
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  EXPECT_FALSE(tab_helper()->ShouldAllowShare());
}

// Tests that share is allowed when an "ALLOW" rule matches the page URL.
TEST_F(DataControlsTabHelperTest, ShouldAllowShareSync_Allowed) {
  SetCopyAllowRule();
  web_state_->SetCurrentURL(GURL(kAllowedUrl));
  EXPECT_TRUE(tab_helper()->ShouldAllowShare());
}

// Tests that IsSearchWithAllowed returns true by default when the feature flag
// is disabled, even if a BLOCK policy is set.
TEST_F(DataControlsTabHelperTest, IsSearchWithAllowed_FeatureDisabled) {
  feature_list_.InitAndDisableFeature(data_controls::kDataControlsSearchWith);
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  EXPECT_TRUE(tab_helper()->IsSearchWithAllowed());
}

// Tests that IsSearchWithAllowed returns true by default when no rules are set.
TEST_F(DataControlsTabHelperTest, IsSearchWithAllowed_Default) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  EXPECT_TRUE(tab_helper()->IsSearchWithAllowed());
}

// Tests that IsSearchWithAllowed returns false when a "BLOCK" rule matches.
TEST_F(DataControlsTabHelperTest, IsSearchWithAllowed_Blocked) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  EXPECT_FALSE(tab_helper()->IsSearchWithAllowed());
}

// Tests that IsSearchWithAllowed returns true when an "ALLOW" rule matches.
TEST_F(DataControlsTabHelperTest, IsSearchWithAllowed_Allowed) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  SetCopyAllowRule();
  web_state_->SetCurrentURL(GURL(kAllowedUrl));
  EXPECT_TRUE(tab_helper()->IsSearchWithAllowed());
}

// Tests that ShouldAllowSearchWith allows the action when the feature is
// disabled.
TEST_F(DataControlsTabHelperTest, ShouldAllowSearchWith_FeatureDisabled) {
  feature_list_.InitAndDisableFeature(data_controls::kDataControlsSearchWith);
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_TRUE(allowed);
        run_loop.Quit();
      }));
  run_loop.Run();
  histogram_tester_.ExpectTotalCount(
      kIOSWebStateDataControlsSearchWithVerdictHistogram, 0);
}

// Tests that ShouldAllowSearchWith allows the action by default.
TEST_F(DataControlsTabHelperTest, ShouldAllowSearchWith_Default) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_TRUE(allowed);
        run_loop.Quit();
      }));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsSearchWithVerdictHistogram,
      data_controls::Rule::Level::kNotSet, 1);
}

// Tests that ShouldAllowSearchWith blocks the action when a "BLOCK" rule
// matches.
TEST_F(DataControlsTabHelperTest, ShouldAllowSearchWith_Blocked) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  SetCopyBlockRule(profile_->GetPrefs());
  web_state_->SetCurrentURL(GURL(kDataControlsBlockedUrl));
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_FALSE(allowed);
        run_loop.Quit();
      }));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsSearchWithVerdictHistogram,
      data_controls::Rule::Level::kBlock, 1);
}

// Tests that ShouldAllowSearchWith allows the action when an "ALLOW" rule
// matches.
TEST_F(DataControlsTabHelperTest, ShouldAllowSearchWith_Allowed) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  SetCopyAllowRule();
  web_state_->SetCurrentURL(GURL(kAllowedUrl));
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_TRUE(allowed);
        run_loop.Quit();
      }));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsSearchWithVerdictHistogram,
      data_controls::Rule::Level::kAllow, 1);
}

// Tests that ShouldAllowSearchWith allows the action when a "REPORT" rule
// matches and reports the action.
TEST_F(DataControlsTabHelperTest, ShouldAllowSearchWith_Report) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  SetCopyReportRule();
  web_state_->SetCurrentURL(GURL(kReportUrl));
  EXPECT_CALL(*reporting_router_, ReportCopy(_, _)).Times(1);
  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_TRUE(allowed);
        run_loop.Quit();
      }));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsSearchWithVerdictHistogram,
      data_controls::Rule::Level::kReport, 1);
}

// Tests that ShouldAllowSearchWith triggers a warning dialog that blocks if not
// bypassed.
TEST_F(DataControlsTabHelperTest, ShouldAllowSearchWith_Warn_NotBypassed) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  SetCopyWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportCopy(_, _)).Times(1);

  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_FALSE(allowed);
        run_loop.Quit();
      }));

  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardActionWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_ACTION_WARN_TITLE)]);

  std::move(handler->_callback).Run(false);
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsSearchWithVerdictHistogram,
      data_controls::Rule::Level::kWarn, 1);
}

// Tests that ShouldAllowSearchWith triggers a warning dialog that allows if
// bypassed, and correctly reports the bypass.
TEST_F(DataControlsTabHelperTest, ShouldAllowSearchWith_Warn_Bypassed) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  SetCopyWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportCopyWarningBypassed(_, _)).Times(1);

  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_TRUE(allowed);
        run_loop.Quit();
      }));

  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardActionWarn);

  std::move(handler->_callback).Run(true);
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsSearchWithVerdictHistogram,
      data_controls::Rule::Level::kWarn, 1);
}

// Tests that ShouldAllowSearchWith includes the organization domain in the
// warning dialog.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowSearchWith_Warn_Bypassed_WithDomain) {
  feature_list_.InitAndEnableFeature(data_controls::kDataControlsSearchWith);
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_),
      "user@" + base::UTF16ToUTF8(kOrganizationDomain),
      signin::ConsentLevel::kSignin);
  SetCopyWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);
  EXPECT_CALL(*reporting_router_, ReportCopyWarningBypassed(_, _)).Times(1);

  base::RunLoop run_loop;
  tab_helper()->ShouldAllowSearchWith(
      10, base::BindLambdaForTesting([&](bool allowed) {
        EXPECT_TRUE(allowed);
        run_loop.Quit();
      }));

  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardActionWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSStringF(
                          IDS_DATA_CONTROLS_WARNED_LABEL_WITH_DOMAIN,
                          std::u16string(kOrganizationDomain))]);

  std::move(handler->_callback).Run(true);
  run_loop.Run();
}

// Tests that paste is blocked when a "WARN" rule matches the page URL and the
// user copies new content before making a decision using the warning dialog.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Warn_NewCopyAction) {
  SetPasteWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  EXPECT_CALL(*reporting_router_, ReportPaste(_, _)).Times(1);

  base::RunLoop run_loop;
  tab_helper()->ShouldAllowPaste(base::BindLambdaForTesting([&](bool allowed) {
    EXPECT_FALSE(allowed);
    run_loop.Quit();
  }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardPasteWarn);
  WarningDialog dialog =
      GetWarningDialog(handler.dialogType, handler.organizationDomain);
  EXPECT_TRUE([dialog.title
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_CLIPBOARD_PASTE_WARN_TITLE)]);
  EXPECT_TRUE([dialog.label
      isEqualToString:l10n_util::GetNSString(IDS_DATA_CONTROLS_WARNED_LABEL)]);
  EXPECT_TRUE([dialog.ok_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CONTINUE_BUTTON)]);
  EXPECT_TRUE([dialog.cancel_button_id
      isEqualToString:l10n_util::GetNSString(
                          IDS_DATA_CONTROLS_PASTE_WARN_CANCEL_BUTTON)]);

  // Change the pasteboard content.
  UIPasteboard.generalPasteboard.string = @"Placeholder";
  run_loop.Run();
}

// Tests that a consecutive paste is blocked while a Data Controls warning
// dialog is showing, that the original paste still resolves from the dialog,
// and that the scan-triggered histogram is not recorded since no scan is
// active.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_Warn_BlockConsecutivePaste) {
  SetPasteWarnRule();
  web_state_->SetCurrentURL(GURL(kWarnUrl));
  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  // Only the original paste reaches the dialog and gets reported.
  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);

  base::test::TestFuture<bool> original_paste;
  tab_helper()->ShouldAllowPaste(original_paste.GetCallback());
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, DialogType::kClipboardPasteWarn);

  // The consecutive paste is blocked synchronously without being evaluated.
  base::test::TestFuture<bool> consecutive_paste;
  tab_helper()->ShouldAllowPaste(consecutive_paste.GetCallback());
  ASSERT_TRUE(consecutive_paste.IsReady());
  EXPECT_FALSE(consecutive_paste.Get());
  histogram_tester_.ExpectTotalCount(
      kIOSPasteProtectionScanTriggeredConsecutivePasteBlockedHistogram, 0);

  // The original warning dialog is still pending and resolves on bypass.
  ASSERT_FALSE(handler->_callback.is_null());
  std::move(handler->_callback).Run(true);
  EXPECT_TRUE(original_paste.Get());
  histogram_tester_.ExpectUniqueSample(
      kIOSWebStateDataControlsClipboardPasteVerdictHistogram,
      Rule::Level::kWarn, 1);
}

// Tests that paste is allowed when Bulk Data Entry connector is enabled, and
// the verdict is not set.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BulkDataEntry_Success) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

// Tests that paste is blocked when Bulk Data Entry connector is enabled, but
// the ProfileIOS is destroyed before Pasted Content Analysis runs.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_ProfileDestroyed) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);

  // Need to set up a different Test ProfileIOS because profile in
  // TestProfileManager cannot be destroyed.
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      IdentityManagerFactory::GetInstance(),
      base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                         BuildIdentityManagerForTests));
  std::unique_ptr<TestProfileIOS> custom_profile = std::move(builder).Build();
  SetBulkDataEntryRule(custom_profile->GetPrefs());

  auto custom_web_state = std::make_unique<web::FakeWebState>();
  custom_web_state->SetBrowserState(custom_profile.get());
  custom_web_state->WasShown();
  OverlayRequestQueue::CreateForWebState(custom_web_state.get());
  DataControlsTabHelper::CreateForWebState(custom_web_state.get());
  DataControlsTabHelper* custom_tab_helper =
      DataControlsTabHelper::FromWebState(custom_web_state.get());

  id<SnackbarCommands> snackbar_handler =
      OCMStrictProtocolMock(@protocol(SnackbarCommands));
  custom_tab_helper->SetSnackbarHandler(snackbar_handler);

  base::test::TestFuture<bool> future;
  custom_tab_helper->ShouldAllowPaste(future.GetCallback());

  // Destroy the profile before the analysis callback runs.
  custom_profile.reset();

  EXPECT_FALSE(future.Get());

  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));
}

// Tests that paste is blocked in RunPastedContentAnalysis when Bulk Data Entry
// connector is enabled and the page URL changes (user navigates away) while
// getting pasteboard content.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_NavigatedAway) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  web_state_->SetCurrentURL(GURL(kAllowedUrl));

  id<SnackbarCommands> snackbar_handler =
      OCMStrictProtocolMock(@protocol(SnackbarCommands));
  tab_helper()->SetSnackbarHandler(snackbar_handler);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Change the URL while getting pasteboard content (after
  // `PasteIfAllowedByDataControls` has passed, but before
  // `RunPastedContentAnalysis` runs). This ensures the rejection is triggered
  // by `RunPastedContentAnalysis`.
  web_state_->SetCurrentURL(GURL(kOtherUrl));

  EXPECT_FALSE(future.Get());

  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));
}

// Tests that consecutive paste is blocked while waiting for scan result.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_BlockConsecutivePaste) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  web_state_->SetCurrentURL(GURL(kAllowedUrl));

  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::WARN));

  // 1 time for the initial warning from Content Analysis and 1 from bypass.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(2);

  base::test::TestFuture<bool> original_paste;
  tab_helper()->ShouldAllowPaste(original_paste.GetCallback());

  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kPastedContentWarn);

  // Simulate a consecutive paste event.
  base::test::TestFuture<bool> consecutive_paste;
  tab_helper()->ShouldAllowPaste(consecutive_paste.GetCallback());
  EXPECT_FALSE(consecutive_paste.Get());
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredConsecutivePasteBlockedHistogram, true,
      1);

  // Simulate user bypass.
  std::move(handler->_callback).Run(true);

  EXPECT_TRUE(original_paste.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that a consecutive paste is blocked while the previous paste is still
// reading the pasteboard content, before its scan request handler is created,
// and that the previous paste still receives its result.
TEST_F(
    DataControlsTabHelperTest,
    ShouldAllowPaste_BulkDataEntry_BlockConsecutivePasteWhileReadingPasteboard) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  // Finish the scan before `kSpinnerOverlayDelay` so the spinner never shows.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      0.5);

  // Ensure pasteboard has some content to trigger analysis.
  ASSERT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Issue both pastes without running any task so that the second one lands
  // while the first one's `GetGeneralPasteboard()` is still pending on the
  // thread pool.
  base::test::TestFuture<bool> original_paste;
  tab_helper()->ShouldAllowPaste(original_paste.GetCallback());
  base::test::TestFuture<bool> consecutive_paste;
  tab_helper()->ShouldAllowPaste(consecutive_paste.GetCallback());

  // The consecutive paste is blocked synchronously.
  ASSERT_TRUE(consecutive_paste.IsReady());
  EXPECT_FALSE(consecutive_paste.Get());
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredConsecutivePasteBlockedHistogram, true,
      1);

  // Let the pasteboard read and the scan finish.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  // The original paste must not have been dropped by the consecutive paste.
  ASSERT_TRUE(original_paste.IsReady());
  EXPECT_TRUE(original_paste.Get());
}

// Tests that no scan request is sent when the paste becomes stale while the
// pasteboard content is being read, and that the paste is blocked.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_NoScanIfStaleWhileReadingPasteboard) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  // Record whether a scan request is sent. The mock never returns a result, so
  // with a regression the paste stays unresolved and only `scan_requested`
  // flips.
  bool scan_requested = false;
  enterprise_connectors::
      SetMockClipboardRequestHandlerWithClosureAndNoResultForTesting(
          enterprise_connectors::TriggeredRule::BLOCK,
          base::BindLambdaForTesting([&] { scan_requested = true; }));

  // Ensure pasteboard has some content to trigger analysis.
  ASSERT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Invalidate the paste while `GetGeneralPasteboard()` is still pending on the
  // thread pool.
  tab_helper()->OnPasteboardContentChanged();

  // Wait for the pasteboard read to finish, which either resolves the paste or
  // sends a scan request.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return future.IsReady() || scan_requested; }));

  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(scan_requested);
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged, 1);
}

// Tests that paste is blocked when a content analysis bulk data entry rule
// blocks it.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_BlockFromContentAnalysis) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  web_state_->SetCurrentURL(GURL(kAllowedUrl));

  id<SnackbarCommands> snackbar_handler =
      OCMStrictProtocolMock(@protocol(SnackbarCommands));
  OCMExpect([snackbar_handler
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                             SnackbarMessage*
                                                                 obj) {
        return [obj.title
            isEqualToString:
                l10n_util::GetNSString(
                    IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_BLOCKED_MESSAGE)];
      }]]);
  tab_helper()->SetSnackbarHandler(snackbar_handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::BLOCK));

  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  EXPECT_FALSE(future.Get());

  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is blocked and warns when a content analysis bulk data entry
// rule warns, and user does not bypass.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_WarnFromContentAnalysis) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  web_state_->SetCurrentURL(GURL(kAllowedUrl));

  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::WARN));

  // 1 time for the initial warning from Content Analysis.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kPastedContentWarn);

  // Simulate user dismissing the warning without bypassing.
  std::move(handler->_callback).Run(false);

  EXPECT_FALSE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is allowed when a content analysis bulk data entry rule
// warns, and user bypasses the warning.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_WarnFromContentAnalysis_Bypassed) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  web_state_->SetCurrentURL(GURL(kAllowedUrl));

  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::WARN));

  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(2);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kPastedContentWarn);

  // Simulate user bypassing the warning.
  std::move(handler->_callback).Run(true);

  EXPECT_TRUE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is allowed when a content analysis bulk data entry rule
// doesn't trigger any blocking action.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_AllowFromContentAnalysis) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  web_state_->SetCurrentURL(GURL(kAllowedUrl));

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::ACTION_UNSPECIFIED));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  EXPECT_TRUE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Test that pasting an image larger than `kMaxUploadSizeBytes` is allowed
// directly without scanning when a content analysis bulk data entry rule is
// set.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_LargeImageAllowedDirectly) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  web_state_->SetCurrentURL(GURL(kAllowedUrl));

  // Set pasteboard image size exceeding `kMaxUploadSizeBytes` (50 MB).
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.items = @[ @{
      UTTypePNG.identifier : [NSMutableData
          dataWithLength:enterprise_connectors::BinaryUploadService::
                             kMaxUploadSizeBytes +
                         1]
    } ];
  })));

  // Set up the mock clipboard request handler factory to return BLOCK if a scan
  // is triggered. Since the image exceeds the upload size limit, it is skipped
  // and no scan is performed, so the paste should be allowed directly.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::BLOCK));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  EXPECT_TRUE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is allowed when a Data Controls rule warns but is bypassed,
// and a content analysis bulk data entry rule doesn't block it.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_Warn_Bypassed_AllowFromContentAnalysis) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();
  SetPasteWarnRule();

  web_state_->SetCurrentURL(GURL(kWarnUrl));

  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::ACTION_UNSPECIFIED));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Wait for the Data Controls warning dialog to show up.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kClipboardPasteWarn);

  // Bypass the Data Controls warning. This should trigger the Content Analysis.
  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);
  std::move(handler->_callback).Run(true);

  EXPECT_TRUE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is blocked when a Data Controls rule warns but is bypassed,
// and a content analysis bulk data entry rule warns but the user does not
// bypass it.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_Warn_Bypassed_WarnFromContentAnalysis) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();
  SetPasteWarnRule();

  web_state_->SetCurrentURL(GURL(kWarnUrl));

  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));
  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::WARN));

  // Warning from Data Controls.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Wait for the Data Controls warning dialog to show up.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kClipboardPasteWarn);

  // Bypass the Data Controls warning. This should trigger the Content Analysis.
  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);
  std::move(handler->_callback).Run(true);

  // Wait for the Content Analysis warning dialog to show up.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kPastedContentWarn);

  // Do not bypass the Content Analysis warning.
  std::move(handler->_callback).Run(false);

  EXPECT_FALSE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is allowed when a Data Controls rule warns but is bypassed,
// and a content analysis bulk data entry rule warns and is bypassed too.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_Warn_Bypassed_WarnFromContentAnalysis_Bypassed) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();
  SetPasteWarnRule();

  web_state_->SetCurrentURL(GURL(kWarnUrl));

  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::WARN));

  // 2 times: once for warning, once for bypass.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(2);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Wait for the Data Controls warning dialog to show up.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kClipboardPasteWarn);

  // Bypass the Data Controls warning. This should trigger the Content Analysis.
  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);
  std::move(handler->_callback).Run(true);

  // Wait for the Content Analysis warning dialog to show up.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kPastedContentWarn);

  // Bypass the Content Analysis warning.
  std::move(handler->_callback).Run(true);

  EXPECT_TRUE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is blocked when a Data Controls rule warns but is bypassed,
// but a content analysis bulk data entry rule blocks it.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_Warn_Bypassed_BlockFromContentAnalysis) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();
  SetPasteWarnRule();

  web_state_->SetCurrentURL(GURL(kWarnUrl));

  FakeEnterpriseCommandsHandler* handler =
      [[FakeEnterpriseCommandsHandler alloc] init];
  tab_helper()->SetEnterpriseCommandsHandler(handler);

  id<SnackbarCommands> snackbar_handler =
      OCMStrictProtocolMock(@protocol(SnackbarCommands));
  OCMExpect([snackbar_handler
      showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                             SnackbarMessage*
                                                                 obj) {
        return [obj.title
            isEqualToString:
                l10n_util::GetNSString(
                    IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_BLOCKED_MESSAGE)];
      }]]);
  tab_helper()->SetSnackbarHandler(snackbar_handler);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Set up the mock clipboard request handler factory.
  enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::CreateTestClipboardRequestHandlerIOS,
          enterprise_connectors::TriggeredRule::BLOCK));

  // 1 time for the block action.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Wait for the Data Controls warning dialog to show up.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !handler->_callback.is_null(); }));
  EXPECT_EQ(handler.dialogType, enterprise::DialogType::kClipboardPasteWarn);

  // Bypass the Data Controls warning. This should trigger the Content Analysis.
  EXPECT_CALL(*reporting_router_, ReportPasteWarningBypassed(_, _)).Times(1);
  std::move(handler->_callback).Run(true);

  // Content analysis will block it, triggering a snackbar and completing with
  // false.
  EXPECT_FALSE(future.Get());

  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that a paste is blocked if the pasteboard content changes during a
// scan.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteboardContentChangedDuringScan) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  SetUpMockClipboardRequestHandlerToTriggerPasteboardChange();

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Wait for the scan to finish. The paste should be blocked because the event
  // became stale.
  EXPECT_FALSE(future.Get());

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that paste is allowed immediately when Bulk Data Entry connector is
// enabled, and the verdict is set to not block.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_AuditOnly_Success) {
  auto fake_dm_token_storage =
      std::make_unique<policy::FakeBrowserDMTokenStorage>();
  fake_dm_token_storage->SetClientId(kFakeClientId);
  fake_dm_token_storage->SetDMToken(kFakeDmToken);
  policy::BrowserDMTokenStorage::SetForTesting(fake_dm_token_storage.get());

  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetAuditOnlyBulkDataEntryRule();

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // This callback will only be run after we get the `RequestHandlerResult`.
  base::test::TestFuture<bool> content_analysis_task;

  // Set up the mock clipboard request handler factory to return BLOCK. Since it
  // is audit-only, the paste should be allowed immediately regardless of the
  // scan result.
  enterprise_connectors::SetMockClipboardRequestHandlerWithClosureForTesting(
      enterprise_connectors::TriggeredRule::BLOCK,
      base::BindRepeating(content_analysis_task.GetRepeatingCallback(), true));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // The paste should be allowed.
  EXPECT_TRUE(future.Get());

  // Verify that the background content analysis runs.
  EXPECT_TRUE(content_analysis_task.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
  policy::BrowserDMTokenStorage::SetForTesting(nullptr);
}

// Tests that paste is allowed immediately when Bulk Data Entry connector is
// enabled, but the scan is cancelled if the content is too large.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_AuditOnly_ScanCancelIfContentTooLarge) {
  auto fake_dm_token_storage =
      std::make_unique<policy::FakeBrowserDMTokenStorage>();
  fake_dm_token_storage->SetClientId(kFakeClientId);
  fake_dm_token_storage->SetDMToken(kFakeDmToken);
  policy::BrowserDMTokenStorage::SetForTesting(fake_dm_token_storage.get());

  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetAuditOnlyBulkDataEntryRule();

  // Set pasteboard content size exceeding 100 MB limit.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.items = @[ @{
      UTTypeUTF8PlainText.identifier : [NSMutableData
          dataWithLength:data_controls::kMaxPasteboardContentSizeToProcess + 1]
    } ];
  })));

  // This callback will only be run after we get the `RequestHandlerResult`.
  base::test::TestFuture<bool> content_analysis_task;

  // Set up the mock clipboard request handler factory to return BLOCK. Since it
  // is audit-only, the paste should be allowed immediately regardless of the
  // scan result.
  enterprise_connectors::SetMockClipboardRequestHandlerWithClosureForTesting(
      enterprise_connectors::TriggeredRule::BLOCK,
      base::BindRepeating(content_analysis_task.GetRepeatingCallback(), true));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // The paste should be allowed.
  EXPECT_TRUE(future.Get());

  // Verify that the callback was not run, indicating no analysis is run.
  EXPECT_FALSE(content_analysis_task.IsReady());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
  policy::BrowserDMTokenStorage::SetForTesting(nullptr);
}

// Tests that exceeding the limit amount of non-blocking scan requests will
// block the next paste.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_BulkDataEntry_AuditOnly_BlockFromExceedingLimit) {
  auto fake_dm_token_storage =
      std::make_unique<policy::FakeBrowserDMTokenStorage>();
  fake_dm_token_storage->SetClientId(kFakeClientId);
  fake_dm_token_storage->SetDMToken(kFakeDmToken);
  policy::BrowserDMTokenStorage::SetForTesting(fake_dm_token_storage.get());

  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetAuditOnlyBulkDataEntryRule();

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // Perform 100 pastes without providing the tab helper with scan results,
  // making the handler stay alive and not destroyed to exceed limit.
  for (size_t i = 0; i < enterprise_connectors::PasteContentAnalysisController::
                             kMaxAuditPasteEvents;
       ++i) {
    // Use `TestFuture` to ensure the creation for the request handler is run.
    // Because getting the pasteboard content and the creation of the handler is
    // asynchronous, adding the `future.Wait()` ensures the main thread wait for
    // them before exiting.
    base::test::TestFuture<void> future;
    enterprise_connectors::
        SetMockClipboardRequestHandlerWithClosureAndNoResultForTesting(
            enterprise_connectors::TriggeredRule::BLOCK,
            future.GetRepeatingCallback());
    tab_helper()->ShouldAllowPaste(base::DoNothing());
    EXPECT_TRUE(future.Wait());
  }

  // The next paste should be blocked because the limit is reached.
  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());
  EXPECT_FALSE(future.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
  policy::BrowserDMTokenStorage::SetForTesting(nullptr);
}

// Tests that the paste spinner overlay is shown if the scan takes longer than
// the delay, and is correctly dismissed once the scan completes.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerShownAndDismissed) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  // Set up the mock clipboard request handler to delay the callback by 2 times
  // the `kSpinnerOverlayDelay` so the overlay should show.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Fast forward by 1.5 * `kSpinnerOverlayDelay`, so that the
  // `kSpinnerOverlayDelay` timer should have fired, showing the overlay.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  EXPECT_EQ(queue->size(), 1UL);
  SpinningOverlayRequestConfig* config =
      queue->front_request()->GetConfig<SpinningOverlayRequestConfig>();
  ASSERT_TRUE(config);
  EXPECT_EQ(config->label_text(), nil);
  EXPECT_FALSE(config->is_cancellable());

  // Fast forward by another `kSpinnerOverlayDelay` (Total fastforward of 2.5
  // times) to let the 2 times scan delay finish.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  // The scan has finished and the overlay should be dismissed.
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that the paste spinner overlay is not shown if the scan takes less than
// the delay.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerNotShownIfLessThanDelay) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  // Set up the mock clipboard request handler factory with a delay less than
  // `kSpinnerOverlayDelay`.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      0.5);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Fast forward by an amount smaller than the scan delay. The overlay should
  // not be shown while the scan is ongoing.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      0.2);
  EXPECT_EQ(queue->size(), 0UL);

  // Fast forward by an amount that will finish the scan but is still less than
  // `kSpinnerOverlayDelay` in total.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      0.4);

  // The scan has finished and the paste should be allowed.
  EXPECT_TRUE(future.Get());

  // The overlay timer should have been canceled when the scan finished, so it
  // is never shown.
  EXPECT_EQ(queue->size(), 0UL);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that the paste spinner overlay is not shown and paste is blocked if
// the tab is hidden before the delay expires.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerNotShownIfTabHiddenBeforeDelay) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  // Set up the mock clipboard request handler to delay the callback by 2 times
  // the `kSpinnerOverlayDelay` so the overlay should show if the tab remains
  // visible.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Simulate navigating away by hiding the current tab before delay expires.
  web_state_->WasHidden();

  // Fast forward by 1.5 * `kSpinnerOverlayDelay`. The timer fires, but because
  // the tab is not visible, the overlay should not be queued.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  EXPECT_EQ(queue->size(), 0UL);

  // Fast forward to let the scan delay finish.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  // The scan has finished and the paste should be blocked because the tab was
  // hidden when the timer fired.
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that the paste spinner overlay is shown and dismissed if the scan
// takes longer than the delay and returns a block verdict.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerDismissedOnBlock) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  // Set up the mock clipboard request handler to delay the callback by 2 times
  // the `kSpinnerOverlayDelay` and return BLOCK.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
              kSpinnerOverlayDelay *
          2,
      enterprise_connectors::TriggeredRule::BLOCK);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Fast forward by 1.5 * `kSpinnerOverlayDelay`, so that the
  // `kSpinnerOverlayDelay` timer should have fired, showing the overlay.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  EXPECT_EQ(queue->size(), 1UL);

  // Fast forward by another `kSpinnerOverlayDelay` to let the scan finish.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  // The scan has finished, paste is blocked, and the overlay is dismissed.
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that if the paste spinner overlay is dismissed externally while being
// displayed, the paste event is invalidated and blocked.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerDismissedExternallyInvalidatesPaste) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  // Set up the mock clipboard request handler to delay the callback by 2 times
  // the `kSpinnerOverlayDelay` so the overlay should show.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Fast forward by 1.5 * `kSpinnerOverlayDelay`, so that the
  // `kSpinnerOverlayDelay` timer should have fired, showing the overlay.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  EXPECT_EQ(queue->size(), 1UL);

  // Simulate an external dismissal of the spinner overlay by canceling all
  // requests in the queue while the spinner is displayed. This triggers
  // `OnPasteSpinnerRemoved()` and invalidates the paste event.
  queue->CancelAllRequests();
  EXPECT_EQ(queue->size(), 0UL);

  // Fast forward by another `kSpinnerOverlayDelay` to let the scan finish.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  // The paste should be blocked because dismissing the spinner invalidated the
  // ongoing paste.
  EXPECT_FALSE(future.Get());

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that dismissing the paste spinner when the scan completes only cancels
// the spinner and preserves unrelated overlays queued behind it.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_DismissingSpinnerPreservesOtherQueuedOverlays) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  ASSERT_EQ(queue->size(), 1UL);

  // Queue an unrelated overlay behind the spinner while the scan is running.
  GURL url("https://example.com");
  std::unique_ptr<OverlayRequest> alert_request =
      OverlayRequest::CreateWithConfig<JavaScriptAlertDialogRequest>(
          web_state_.get(), url, url::Origin::Create(url), @"alert");
  OverlayRequest* alert_request_ptr = alert_request.get();
  queue->AddRequest(std::move(alert_request));
  ASSERT_EQ(queue->size(), 2UL);

  // Finish the scan and verify only the spinner was canceled.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(queue->size(), 1UL);
  EXPECT_EQ(queue->front_request(), alert_request_ptr);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that a committed cross-document navigation that started before the
// paste still cancels the paste spinner and invalidates the paste in
// `DidFinishNavigation()`.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerDismissedOnCommittedNavigationAfterPaste) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  // A navigation starts while `paste_event_state_` is `kIdle`.
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  navigation_context.SetIsSameDocument(false);
  web_state_->OnNavigationStarted(&navigation_context);

  // User pastes before the navigation commits, and the spinner is displayed.
  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  EXPECT_EQ(queue->size(), 1UL);

  // When the cross-document navigation commits, the spinner must be canceled
  // and the paste invalidated.
  web_state_->OnNavigationFinished(&navigation_context);
  EXPECT_EQ(queue->size(), 0UL);

  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kNavigatedAway, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that when another overlay cancels the paste spinner overlay and queues
// itself while the spinner is dismissing, `OnPasteSpinnerRemoved()` invalidates
// the paste without canceling the interrupting overlay.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_InterruptingOverlayNotCanceledBySpinnerDismissal) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  // Attach an `OverlayPresenter` with a `FakeOverlayPresentationContext` so the
  // spinner request stays alive until its dismissal completes, matching real
  // overlay interruption timing.
  TestBrowser browser(profile_.get());
  web::WebState* raw_web_state = web_state_.get();
  browser.GetWebStateList()->InsertWebState(
      std::move(web_state_),
      WebStateList::InsertionParams::Automatic().Activate());
  FakeOverlayPresentationContext presentation_context;
  OverlayPresenter* presenter =
      OverlayPresenter::FromBrowser(&browser, OverlayModality::kWebContentArea);
  presenter->SetPresentationContext(&presentation_context);

  // Reset the presentation context before `presenter` is destroyed (even on
  // early assertion failure) to satisfy `~OverlayPresenterImpl()`'s DCHECK.
  base::ScopedClosureRunner reset_presentation_context(
      base::BindOnce(&OverlayPresenter::SetPresentationContext,
                     base::Unretained(presenter), nullptr));

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      raw_web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  ASSERT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  DataControlsTabHelper::FromWebState(raw_web_state)
      ->ShouldAllowPaste(future.GetCallback());

  // Fast forward past `kSpinnerOverlayDelay` so the spinner is queued and
  // presented.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  ASSERT_EQ(queue->size(), 1UL);
  OverlayRequest* spinner_request = queue->front_request();
  EXPECT_EQ(presentation_context.GetPresentationState(spinner_request),
            FakeOverlayPresentationContext::PresentationState::kPresented);

  // Hold dismissal callbacks so the interrupting overlay is queued before the
  // spinner's UI finishes dismissing.
  presentation_context.SetDismissalCallbacksEnabled(false);
  queue->CancelAllRequests();
  GURL url("https://example.com");
  std::unique_ptr<OverlayRequest> interrupting_request =
      OverlayRequest::CreateWithConfig<JavaScriptAlertDialogRequest>(
          raw_web_state, url, url::Origin::Create(url), @"alert");
  OverlayRequest* interrupting_request_ptr = interrupting_request.get();
  queue->AddRequest(std::move(interrupting_request));

  // Complete spinner dismissal and verify the interrupting overlay remains in
  // the queue and is presented.
  presentation_context.SetDismissalCallbacksEnabled(true);

  // The interrupting overlay must remain in the queue and be presented, rather
  // than being canceled by the spinner's dismissal handler.
  EXPECT_EQ(queue->size(), 1UL);
  EXPECT_EQ(queue->front_request(), interrupting_request_ptr);
  EXPECT_EQ(presentation_context.GetPresentationState(interrupting_request_ptr),
            FakeOverlayPresentationContext::PresentationState::kPresented);

  // Let the scan finish and verify the paste is blocked without canceling the
  // interrupting overlay.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 1UL);
  EXPECT_EQ(queue->front_request(), interrupting_request_ptr);

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that the paste spinner overlay is shown and dismissed if the user
// navigates to a different tab while the overlay is displayed.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerDismissedIfTabHiddenWhileDisplayed) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  // Set up the mock clipboard request handler to delay the callback by 2 times
  // the `kSpinnerOverlayDelay` so the overlay should show.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Fast forward by 1.5 * `kSpinnerOverlayDelay`, so that the
  // `kSpinnerOverlayDelay` timer should have fired, showing the overlay.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  EXPECT_EQ(queue->size(), 1UL);

  // Simulate navigating away by hiding the current tab while the overlay is
  // displayed. This should dismiss the spinner immediately.
  web_state_->WasHidden();
  EXPECT_EQ(queue->size(), 0UL);

  // Fast forward by another `kSpinnerOverlayDelay` to let the scan finish.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  // The paste should be blocked because the tab was hidden.
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that the paste spinner overlay is shown and dismissed if the pasteboard
// content changed while the overlay is displayed.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerDismissedOnPasteboardContentChanged) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(queue->size(), 0UL);

  // Set up the mock clipboard request handler to delay the callback by 2 times
  // the `kSpinnerOverlayDelay` so the overlay should show.
  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  // Ensure pasteboard has some content to trigger analysis.
  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  // Fast forward by 1.5 * `kSpinnerOverlayDelay`, so that the
  // `kSpinnerOverlayDelay` timer should have fired, showing the overlay.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  EXPECT_EQ(queue->size(), 1UL);

  // Simulate pasteboard content change while the spinner is displayed.
  // This should dismiss the spinner immediately.
  tab_helper()->OnPasteboardContentChanged();
  EXPECT_EQ(queue->size(), 0UL);

  // Fast forward by another `kSpinnerOverlayDelay` to let the scan finish.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  // The paste should be blocked because the paste event became stale.
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

}  // namespace data_controls
