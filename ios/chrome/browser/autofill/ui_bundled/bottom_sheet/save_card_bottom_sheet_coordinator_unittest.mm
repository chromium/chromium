// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/ui_bundled/bottom_sheet/save_card_bottom_sheet_coordinator.h"

#import <Foundation/Foundation.h>

#import <string>

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/autofill/core/browser/payments/autofill_save_card_delegate.h"
#import "components/autofill/core/browser/payments/autofill_save_card_ui_info.h"
#import "components/autofill/ios/browser/credit_card_save_metrics_ios.h"
#import "components/grit/components_scaled_resources.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_java_script_feature.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/save_card_bottom_sheet_model.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/public/scan_card_metrics.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/ui/payments_scan_save_and_fill_edit_view_controller.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/settings/ui_bundled/credit_card_scanner/credit_card_scanner_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/credit_card_scanner/credit_card_scanner_coordinator_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/credit_card_scanner/credit_card_scanner_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {
NSString* const kTestLinkURL = @"https://example.test";
}  // namespace

class SaveCardBottomSheetCoordinatorTest : public PlatformTest {
 public:
  SaveCardBottomSheetCoordinatorTest() {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    auto fake_web_state = std::make_unique<web::FakeWebState>();
    fake_web_state->SetBrowserState(profile_.get());
    fake_web_state->SetWebFramesManager(
        AutofillBottomSheetJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::make_unique<web::FakeWebFramesManager>());
    int web_state_index =
        browser_->GetWebStateList()->InsertWebState(std::move(fake_web_state));
    browser_->GetWebStateList()->ActivateWebStateAt(web_state_index);
    web::WebState* web_state =
        browser_->GetWebStateList()->GetWebStateAt(web_state_index);

    // Set details of the ui info required for the coordinator to start.
    autofill::AutofillSaveCardUiInfo ui_info =
        autofill::AutofillSaveCardUiInfo();
    ui_info.logo_icon_id = IDR_AUTOFILL_GOOGLE_PAY;
    ui_info.issuer_icon_id = IDR_AUTOFILL_METADATA_CC_VISA;
    // Coordinator tests simulate a server upload save flow.
    ui_info.is_for_upload = true;
    ui_info.card_label = std::u16string(u"CardName ****2345");
    ui_info.card_sub_label = std::u16string(u"01/29");

    // Create the tab helper that will hold the model.
    ActorTabHelper::CreateForWebState(web_state);
    AutofillBottomSheetTabHelper::CreateForWebState(web_state);
    AutofillBottomSheetTabHelper::FromWebState(web_state)
        ->ShowSaveCardBottomSheet(
            std::make_unique<autofill::SaveCardBottomSheetModel>(
                std::move(ui_info),
                std::make_unique<autofill::AutofillSaveCardDelegate>(
                    /*save_card_callback=*/static_cast<
                        autofill::payments::PaymentsAutofillClient::
                            UploadSaveCardPromptCallback>(base::DoNothing()),
                    autofill::payments::PaymentsAutofillClient::
                        SaveCreditCardOptions()
                            .with_num_strikes(0))));

    window_ = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    window_.rootViewController = [[UIViewController alloc] init];
    [window_ addSubview:window_.rootViewController.view];
    UIView.animationsEnabled = NO;

    scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:scene_handler_
                     forProtocol:@protocol(SceneCommands)];

    autofill_commands_handler_ = OCMProtocolMock(@protocol(AutofillCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:autofill_commands_handler_
                     forProtocol:@protocol(AutofillCommands)];

    coordinator_ = [[SaveCardBottomSheetCoordinator alloc]
        initWithBaseViewController:window_.rootViewController
                           browser:browser_.get()];
  }

  ~SaveCardBottomSheetCoordinatorTest() override {
    EXPECT_OCMOCK_VERIFY((id)scene_handler_);
    EXPECT_OCMOCK_VERIFY((id)autofill_commands_handler_);
  }

 protected:
  // Replaces the prompt staged on the active tab with a Scan and Save prompt.
  void StageScanAndSaveModel() {
    autofill::AutofillSaveCardUiInfo ui_info;
    ui_info.logo_icon_id = IDR_AUTOFILL_GOOGLE_PAY;
    ui_info.issuer_icon_id = IDR_AUTOFILL_METADATA_CC_VISA;
    ui_info.is_for_upload = true;
    autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions options;
    options.source_feature = autofill::payments::PaymentsAutofillClient::
        SourceFeature::kScanCardSaveAndFill;
    AutofillBottomSheetTabHelper::FromWebState(
        browser_->GetWebStateList()->GetActiveWebState())
        ->ShowSaveCardBottomSheet(
            std::make_unique<autofill::SaveCardBottomSheetModel>(
                std::move(ui_info),
                std::make_unique<autofill::AutofillSaveCardDelegate>(
                    static_cast<autofill::payments::PaymentsAutofillClient::
                                    CardSaveAndFillDialogCallback>(
                        base::DoNothing()),
                    options)));
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UIWindow* window_;
  id<SceneCommands> scene_handler_;
  id<AutofillCommands> autofill_commands_handler_;
  SaveCardBottomSheetCoordinator* coordinator_;
};

// Test when link is clicked, new tab is opened and bottomsheet
// result `kLinkClicked` is logged.
TEST_F(SaveCardBottomSheetCoordinatorTest, OpensNewTabForLinkClicked) {
  base::HistogramTester histogram_tester;

  [coordinator_ start];
  CrURL* url = [[CrURL alloc] initWithNSURL:[NSURL URLWithString:kTestLinkURL]];

  OCMExpect([scene_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^(OpenNewTabCommand* command) {
        return command.URL == url.gurl;
      }]]);

  [coordinator_ didTapLinkURL:url];

  [coordinator_ stop];

  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptResult.IOS.Server.BottomSheet.NumStrikes.0."
      "NoFixFlow.SavingWithoutCvc",
      autofill::autofill_metrics::SaveCreditCardPromptResultIOS::kLinkClicked,
      /*expected_count=*/1);
}

// Test that tapping a link with a non-HTTP(S) scheme or an invalid HTTP(S) URL
// does not open a new tab or record metrics.
TEST_F(SaveCardBottomSheetCoordinatorTest,
       DoesNotOpenNewTabForNonHttpOrHttpsOrInvalidURL) {
  base::HistogramTester histogram_tester;

  [coordinator_ start];

  CrURL* non_http_url = [[CrURL alloc] initWithGURL:GURL("chrome://version")];
  CrURL* invalid_http_url =
      [[CrURL alloc] initWithGURL:GURL("http://example.com:9999999")];

  OCMReject([scene_handler_ openURLInNewTab:[OCMArg any]]);

  [coordinator_ didTapLinkURL:non_http_url];
  [coordinator_ didTapLinkURL:invalid_http_url];
  [coordinator_ stop];

  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptResult.IOS.Server.BottomSheet.NumStrikes.0."
      "NoFixFlow.SavingWithoutCvc",
      autofill::autofill_metrics::SaveCreditCardPromptResultIOS::kLinkClicked,
      /*expected_count=*/0);
}

// Test `OnViewDisappeared` dismisses bottomsheet and bottomsheet result
// `kSwiped` is logged.
TEST_F(SaveCardBottomSheetCoordinatorTest, OnViewDisappeared) {
  base::HistogramTester histogram_tester;

  [coordinator_ start];

  OCMExpect([autofill_commands_handler_ dismissSaveCardBottomSheet]);
  [coordinator_ onViewDisappeared];

  [coordinator_ stop];

  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptResult.IOS.Server.BottomSheet.NumStrikes.0."
      "NoFixFlow.SavingWithoutCvc",
      autofill::autofill_metrics::SaveCreditCardPromptResultIOS::kSwiped,
      /*expected_count=*/1);
}

// Exposes the private Save action so tests can simulate tapping Save.
@interface PaymentsScanSaveAndFillEditViewController (Testing)
- (void)didTapSave;
@end

// Tests that starting the coordinator for a scan-and-save flow presents the
// ScannedCardBottomSheetViewController and executes the completion block.
@interface SaveCardBottomSheetCoordinator (Testing)
- (void)creditCardScannerCoordinatorDidFinish:
    (CreditCardScannerCoordinator*)coordinator;
@end

TEST_F(SaveCardBottomSheetCoordinatorTest,
       ScanAndSaveFlowPresentsScannedCardBottomSheet) {
  web::WebState* web_state = browser_->GetWebStateList()->GetWebStateAt(0);

  autofill::AutofillSaveCardUiInfo ui_info = autofill::AutofillSaveCardUiInfo();
  ui_info.logo_icon_id = IDR_AUTOFILL_GOOGLE_PAY;
  ui_info.issuer_icon_id = IDR_AUTOFILL_METADATA_CC_VISA;
  autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions options;

  options.source_feature = autofill::payments::PaymentsAutofillClient::
      SourceFeature::kScanCardSaveAndFill;

  AutofillBottomSheetTabHelper::FromWebState(web_state)
      ->ShowSaveCardBottomSheet(
          std::make_unique<autofill::SaveCardBottomSheetModel>(
              std::move(ui_info),
              std::make_unique<autofill::AutofillSaveCardDelegate>(
                  static_cast<autofill::payments::PaymentsAutofillClient::
                                  CardSaveAndFillDialogCallback>(
                      base::DoNothing()),
                  options)));

  id mock_base_view_controller = OCMClassMock([UIViewController class]);
  coordinator_ = [[SaveCardBottomSheetCoordinator alloc]
      initWithBaseViewController:mock_base_view_controller
                         browser:browser_.get()];

  OCMExpect([mock_base_view_controller
      presentViewController:[OCMArg checkWithBlock:^BOOL(id viewController) {
        return [viewController
            isKindOfClass:[CreditCardScannerViewController class]];
      }]
                   animated:YES
                 completion:[OCMArg any]]);

  [coordinator_ start];

  EXPECT_OCMOCK_VERIFY(mock_base_view_controller);

  OCMExpect([mock_base_view_controller
      presentViewController:[OCMArg checkWithBlock:^BOOL(id viewController) {
        if ([viewController isKindOfClass:[UINavigationController class]]) {
          UINavigationController* navigationController =
              (UINavigationController*)viewController;
          return [navigationController.viewControllers.firstObject
              isKindOfClass:[PaymentsScanSaveAndFillEditViewController class]];
        }
        return NO;
      }]
                   animated:YES
                 completion:[OCMArg any]]);

  [coordinator_ creditCardScannerCoordinatorDidFinish:nil];

  EXPECT_OCMOCK_VERIFY(mock_base_view_controller);
}

// Tests that reshowing a Scan and Save coordinator after a legal link click
// skips the scanner and presents the edit view controller directly.
TEST_F(SaveCardBottomSheetCoordinatorTest,
       ScanAndSaveReshowSkipsScannerAndPresentsEditSheet) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn,
                                 kAutofillReshowScanCardPromptOnTabReturn},
                                {});
  StageScanAndSaveModel();

  id mock_base_view_controller = OCMClassMock([UIViewController class]);
  coordinator_ = [[SaveCardBottomSheetCoordinator alloc]
      initWithBaseViewController:mock_base_view_controller
                         browser:browser_.get()];

  [coordinator_ start];

  CrURL* url = [[CrURL alloc] initWithNSURL:[NSURL URLWithString:kTestLinkURL]];
  OCMExpect([scene_handler_ openURLInNewTab:[OCMArg any]]);
  [coordinator_ didTapLinkURL:url];
  [coordinator_ stop];

  // Simulate tab return by starting a new coordinator on the same tab.
  SaveCardBottomSheetCoordinator* reshow_coordinator =
      [[SaveCardBottomSheetCoordinator alloc]
          initWithBaseViewController:mock_base_view_controller
                             browser:browser_.get()];
  OCMReject([mock_base_view_controller
      presentViewController:[OCMArg
                                isKindOfClass:[CreditCardScannerViewController
                                                  class]]
                   animated:YES
                 completion:[OCMArg any]]);
  OCMExpect([mock_base_view_controller
      presentViewController:[OCMArg checkWithBlock:^BOOL(id view_controller) {
        UINavigationController* navigation_controller =
            base::apple::ObjCCast<UINavigationController>(view_controller);
        return [navigation_controller.viewControllers.firstObject
            isKindOfClass:[PaymentsScanSaveAndFillEditViewController class]];
      }]
                   animated:YES
                 completion:[OCMArg any]]);
  [reshow_coordinator start];
  EXPECT_OCMOCK_VERIFY(mock_base_view_controller);
  [reshow_coordinator stop];
}

// Tests that a Scan and Save sheet closed for a legal link logs nothing to
// `IOS.ScanCardOfferToSave`, and the reshown sheet logs only `kAccept` on Save.
TEST_F(SaveCardBottomSheetCoordinatorTest,
       ScanAndSaveLinkClickThenReshowSaveLogsOnlyAccept) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn,
                                 kAutofillReshowScanCardPromptOnTabReturn},
                                {});
  base::HistogramTester histogram_tester;
  StageScanAndSaveModel();

  id mock_base_view_controller = OCMClassMock([UIViewController class]);
  __block PaymentsScanSaveAndFillEditViewController* edit_view_controller;
  OCMStub([mock_base_view_controller
      presentViewController:[OCMArg checkWithBlock:^BOOL(id view_controller) {
        UINavigationController* navigation_controller =
            base::apple::ObjCCast<UINavigationController>(view_controller);
        edit_view_controller =
            base::apple::ObjCCast<PaymentsScanSaveAndFillEditViewController>(
                navigation_controller.viewControllers.firstObject);
        return YES;
      }]
                   animated:YES
                 completion:[OCMArg any]]);
  coordinator_ = [[SaveCardBottomSheetCoordinator alloc]
      initWithBaseViewController:mock_base_view_controller
                         browser:browser_.get()];
  [coordinator_ start];
  [coordinator_ creditCardScannerCoordinatorDidFinish:nil];
  ASSERT_TRUE(edit_view_controller);

  OCMExpect([scene_handler_ openURLInNewTab:[OCMArg any]]);
  [coordinator_
      didTapLinkURL:[[CrURL alloc]
                        initWithNSURL:[NSURL URLWithString:kTestLinkURL]]];
  [edit_view_controller viewDidDisappear:NO];
  [coordinator_ stop];
  histogram_tester.ExpectTotalCount(kScanCardOfferToSaveHistogram, 0);

  edit_view_controller = nil;
  SaveCardBottomSheetCoordinator* reshow_coordinator =
      [[SaveCardBottomSheetCoordinator alloc]
          initWithBaseViewController:mock_base_view_controller
                             browser:browser_.get()];
  [reshow_coordinator start];
  ASSERT_TRUE(edit_view_controller);
  [edit_view_controller didTapSave];
  [reshow_coordinator stop];

  histogram_tester.ExpectUniqueSample(kScanCardOfferToSaveHistogram,
                                      ScanCardOfferToSaveAction::kAccept, 1);
}
