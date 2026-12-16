// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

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
#import "components/enterprise/connectors/core/common.h"
#import "components/enterprise/data_controls/core/browser/features.h"
#import "components/enterprise/data_controls/core/browser/prefs.h"
#import "components/enterprise/data_controls/core/browser/test_utils.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_content_analysis_controller.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_protection_metrics.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/test/cloud_content_scanning_test_utils.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/test/test_clipboard_request_handler_ios.h"
#import "ios/chrome/browser/enterprise/common/test/mock_reporting_event_router.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_metrics.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_test_utils.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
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
inline constexpr std::u16string_view kOrganizationDomain = u"google.com";

}  // namespace

// Unit tests for DataControlsTabHelper.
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

  void SetBulkDataEntryRule(bool block_until_verdict = true) {
    enterprise_connectors::SetBulkDataEntryRuleForTesting(profile_->GetPrefs(),
                                                          block_until_verdict);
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

  // A navigation starts while no paste is active.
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

// Tests that an audit-only Bulk Data Entry rule allows the paste through
// `DataControlsTabHelper` immediately and runs the background content scan.
TEST_F(DataControlsTabHelperTest, ShouldAllowPaste_BulkDataEntry_AuditOnly) {
  policy::FakeBrowserDMTokenStorage fake_dm_token_storage;
  fake_dm_token_storage.SetClientId("fake-client-id");
  fake_dm_token_storage.SetDMToken("fake-dm-token");

  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule(/*block_until_verdict=*/false);

  EXPECT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> content_analysis_task;
  enterprise_connectors::SetMockClipboardRequestHandlerWithClosureForTesting(
      enterprise_connectors::TriggeredRule::BLOCK,
      base::BindRepeating(content_analysis_task.GetRepeatingCallback(), true));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_TRUE(content_analysis_task.Get());

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that the paste spinner overlay is dismissed, the paste is blocked, and
// `kInvalidTabState` is recorded if the renderer process terminates during a
// scan.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_PasteSpinnerDismissedOnRenderProcessGone) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  ASSERT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  ASSERT_EQ(queue->size(), 1UL);

  web_state_->OnRenderProcessGone();
  EXPECT_EQ(queue->size(), 0UL);

  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState, 1);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

// Tests that destroying the `WebState` during an active paste scan records
// `kInvalidTabState` once without recording an external spinner interruption.
TEST_F(DataControlsTabHelperTest,
       ShouldAllowPaste_WebStateDestroyedDuringScan) {
  feature_list_.InitAndEnableFeature(
      enterprise_connectors::kEnableBulkDataEntryConnectorIOS);
  SetBulkDataEntryRule();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  SetUpMockClipboardRequestHandlerWithDelay(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      2);

  ASSERT_TRUE(WaitForPasteboardContentChanged(base::BindOnce(^{
    UIPasteboard.generalPasteboard.string = @"test string";
  })));

  base::test::TestFuture<bool> future;
  tab_helper()->ShouldAllowPaste(future.GetCallback());

  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay *
      1.5);
  ASSERT_EQ(queue->size(), 1UL);

  web_state_.reset();

  // Let the delayed scan timer finish to verify no crash after destruction.
  task_environment_.FastForwardBy(
      enterprise_connectors::PasteContentAnalysisController::
          kSpinnerOverlayDelay);

  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState, 1);
  histogram_tester_.ExpectBucketCount(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 0);

  enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
}

}  // namespace data_controls
