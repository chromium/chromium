// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/ui_bundled/bottom_sheet/save_card_bottom_sheet_mediator.h"

#import <Foundation/Foundation.h>

#import <string>
#import <tuple>
#import <variant>

#import "base/functional/callback_helpers.h"
#import "base/strings/strcat.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/autofill/core/browser/metrics/payments/credit_card_save_metrics.h"
#import "components/autofill/core/browser/payments/autofill_save_card_ui_info.h"
#import "components/autofill/core/browser/payments/payments_autofill_client.h"
#import "components/autofill/core/browser/payments/test_legal_message_line.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/common/autofill_payments_features.h"
#import "components/autofill/ios/browser/credit_card_save_metrics_ios.h"
#import "components/grit/components_scaled_resources.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_java_script_feature.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/save_card_bottom_sheet_model.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/message/autofill_legal_message_line.h"
#import "ios/chrome/browser/autofill/public/scan_card_metrics.h"
#import "ios/chrome/browser/autofill/ui_bundled/autofill_credit_card_ui_type.h"
#import "ios/chrome/browser/autofill/ui_bundled/bottom_sheet/save_card_bottom_sheet_consumer.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/ui/util/accessibility_util.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

using ::testing::AllOf;
using ::testing::Field;
using ::testing::Optional;
using LegacySaveCardPromptResult =
    autofill::autofill_metrics::LegacySaveCardPromptResult;
using SaveCardPromptOffer = autofill::autofill_metrics::SaveCardPromptOffer;
using SaveCardPromptResult = autofill::autofill_metrics::SaveCardPromptResult;
using SaveCreditCardPromptResultIOS =
    autofill::autofill_metrics::SaveCreditCardPromptResultIOS;

constexpr std::string_view kSaveCreditCardPromptOfferBaseHistogram =
    "Autofill.SaveCreditCardPromptOffer.IOS";
constexpr std::string_view kSaveCreditCardPromptResultIOSPrefix =
    "Autofill.SaveCreditCardPromptResult.IOS.Server.BottomSheet.NumStrikes.0."
    "NoFixFlow";
constexpr std::string_view kSaveCreditCardPromptResultIOSPrefixForLocalSave =
    "Autofill.SaveCreditCardPromptResult.IOS.Local.BottomSheet.NumStrikes.0."
    "NoFixFlow";
constexpr std::string_view kSavingWithoutCvcSuffix = ".SavingWithoutCvc";
constexpr std::string_view kCreditCardUploadLoadingShownPrefix =
    "Autofill.CreditCardUpload.LoadingShown";
constexpr std::string_view kCreditCardUploadLoadingResultPrefix =
    "Autofill.CreditCardUpload.LoadingResult";
constexpr std::string_view kCreditCardUploadSuccessConfirmationShownPrefix =
    "Autofill.CreditCardUpload.ConfirmationShown";
constexpr std::string_view kCreditCardUploadSuccessConfirmationResultPrefix =
    "Autofill.CreditCardUpload.ConfirmationResult";
constexpr char16_t kScannedCardNumber[] = u"4111111111111111";
constexpr char16_t kScannedExpirationMonth[] = u"11";
constexpr char16_t kScannedExpirationYear[] = u"28";
constexpr char16_t kCardNumber[] = u"4242424242424242";
constexpr char16_t kExpirationDate[] = u"12/2030";
constexpr char16_t kExpirationMonth[] = u"12";
constexpr char16_t kExpirationYear[] = u"2030";
constexpr char16_t kCardholderName[] = u"Jane Doe";
constexpr char16_t kCVC[] = u"123";
constexpr char16_t kNickname[] = u"Personal";

autofill::AutofillSaveCardUiInfo CreateAutofillSaveCardUiInfo(bool for_upload) {
  autofill::AutofillSaveCardUiInfo ui_info = autofill::AutofillSaveCardUiInfo();
  ui_info.is_for_upload = for_upload;
  ui_info.title_text = std::u16string(u"Title");
  ui_info.description_text = std::u16string(u"Description Text");
  ui_info.logo_icon_id = IDR_INFOBAR_AUTOFILL_CC;
  ui_info.logo_icon_description = std::u16string(u"Logo description");
  ui_info.confirm_text =
      l10n_util::GetStringUTF16(IDS_AUTOFILL_SAVE_CARD_INFOBAR_ACCEPT);
  ui_info.cancel_text =
      for_upload
          ? l10n_util::GetStringUTF16(IDS_AUTOFILL_NO_THANKS_MOBILE_UPLOAD_SAVE)
          : l10n_util::GetStringUTF16(IDS_AUTOFILL_NO_THANKS_MOBILE_LOCAL_SAVE);
  ui_info.card_label = std::u16string(u"CardName ****2345");
  ui_info.card_sub_label = std::u16string(u"MM/YY");
  ui_info.card_description = std::u16string(u"Card description");
  ui_info.issuer_icon_id = IDR_AUTOFILL_METADATA_CC_VISA;
  ui_info.legal_message_lines =
      autofill::LegalMessageLines({autofill::TestLegalMessageLine(
          /*ascii_text=*/"Save Card Legal Message",
          /*links=*/{
              autofill::LegalMessageLine::Link(
                  /*start=*/3, /*end=*/4, /*url_spec=*/"https://savecard.test"),
          })});
  ui_info.loading_description = std::u16string(u"Loading description");
  return ui_info;
}

}  // namespace

@interface FakeSaveCardBottomSheetConsumer
    : NSObject <SaveCardBottomSheetConsumer>

@property(nonatomic, strong) UIImage* aboveTitleImage;
@property(nonatomic, copy) NSString* aboveTitleImageDescription;
@property(nonatomic, copy) NSString* title;
@property(nonatomic, copy) NSString* subtitle;
@property(nonatomic, copy) NSString* acceptActionText;
@property(nonatomic, copy) NSString* cancelActionText;
@property(nonatomic, copy) NSString* cardNameAndLastFourDigits;
@property(nonatomic, copy) NSString* expiryDate;
@property(nonatomic, copy) NSString* cardAccessibilityLabel;
@property(nonatomic, strong) UIImage* issuerIcon;
@property(nonatomic, strong) NSArray<AutofillLegalMessageLine*>* legalMessages;
@property(nonatomic, assign) BOOL saveButtonEnabled;
@property(nonatomic, copy) NSString* restoredCardNumber;
@property(nonatomic, copy) NSString* restoredExpirationDate;
@property(nonatomic, copy) NSString* restoredCardholderName;
@property(nonatomic, copy) NSString* restoredCVC;
@property(nonatomic, copy) NSString* restoredNickname;
@property(nonatomic, copy) NSString* restoredScannedCardNumber;
@property(nonatomic, copy) NSString* restoredScannedExpirationMonth;
@property(nonatomic, copy) NSString* restoredScannedExpirationYear;

@end

@implementation FakeSaveCardBottomSheetConsumer

- (void)restoreCardNumber:(NSString*)cardNumber
            expirationDate:(NSString*)expirationDate
            cardholderName:(NSString*)cardholderName
                       CVC:(NSString*)CVC
                  nickname:(NSString*)nickname
         scannedCardNumber:(NSString*)scannedCardNumber
    scannedExpirationMonth:(NSString*)scannedExpirationMonth
     scannedExpirationYear:(NSString*)scannedExpirationYear {
  self.restoredCardNumber = cardNumber;
  self.restoredExpirationDate = expirationDate;
  self.restoredCardholderName = cardholderName;
  self.restoredCVC = CVC;
  self.restoredNickname = nickname;
  self.restoredScannedCardNumber = scannedCardNumber;
  self.restoredScannedExpirationMonth = scannedExpirationMonth;
  self.restoredScannedExpirationYear = scannedExpirationYear;
}

- (void)setCardNameAndLastFourDigits:(NSString*)label
                  withCardExpiryDate:(NSString*)subLabel
                         andCardIcon:(UIImage*)issuerIcon
           andCardAccessibilityLabel:(NSString*)accessibilityLabel {
  self.cardNameAndLastFourDigits = label;
  self.expiryDate = subLabel;
  self.issuerIcon = issuerIcon;
  self.cardAccessibilityLabel = accessibilityLabel;
}

- (void)showLoadingStateWithAccessibilityLabel:(NSString*)accessibilityLabel {
}

- (void)showConfirmationState {
}

@end

class MockSaveCardBottomSheetModel : public autofill::SaveCardBottomSheetModel {
 public:
  MockSaveCardBottomSheetModel(
      autofill::AutofillSaveCardUiInfo ui_info,
      std::variant<autofill::payments::PaymentsAutofillClient::
                       LocalSaveCardPromptCallback,
                   autofill::payments::PaymentsAutofillClient::
                       UploadSaveCardPromptCallback,
                   autofill::payments::PaymentsAutofillClient::
                       CardSaveAndFillDialogCallback> save_card_callback,
      autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions options)
      : SaveCardBottomSheetModel(
            std::move(ui_info),
            std::make_unique<autofill::AutofillSaveCardDelegate>(
                std::move(save_card_callback),
                std::move(options))) {}

  MOCK_METHOD(void, OnAccepted, (), (override));
  MOCK_METHOD(void, OnCanceled, (), (override));
  MOCK_METHOD(void,
              OnUpdatedAndAcceptedForSaveAndFill,
              (autofill::payments::PaymentsAutofillClient::
                   UserProvidedCardSaveAndFillDetails details),
              (override));
};

class SaveCardBottomSheetMediatorTest : public PlatformTest {
 public:
  SaveCardBottomSheetMediatorTest(bool for_upload = true) {
    task_environment_ = std::make_unique<web::WebTaskEnvironment>(
        base::test::TaskEnvironment::TimeSource::MOCK_TIME);
    mock_autofill_commands_handler_ =
        OCMProtocolMock(@protocol(AutofillCommands));
    using Variant = std::variant<
        autofill::payments::PaymentsAutofillClient::LocalSaveCardPromptCallback,
        autofill::payments::PaymentsAutofillClient::
            UploadSaveCardPromptCallback,
        autofill::payments::PaymentsAutofillClient::
            CardSaveAndFillDialogCallback>;
    std::unique_ptr<MockSaveCardBottomSheetModel> model =
        std::make_unique<MockSaveCardBottomSheetModel>(
            CreateAutofillSaveCardUiInfo(for_upload),
            for_upload
                ? Variant(
                      static_cast<autofill::payments::PaymentsAutofillClient::
                                      UploadSaveCardPromptCallback>(
                          base::DoNothing()))
                : Variant(
                      static_cast<autofill::payments::PaymentsAutofillClient::
                                      LocalSaveCardPromptCallback>(
                          base::DoNothing())),

            autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions()
                .with_num_strikes(0));
    model_ = model.get();
    mediator_ = [[SaveCardBottomSheetMediator alloc]
                initWithUIModel:std::move(model)
        autofillCommandsHandler:mock_autofill_commands_handler_];
  }

  ~SaveCardBottomSheetMediatorTest() override {
    model_ = nullptr;
    [mediator_ disconnect];
    EXPECT_OCMOCK_VERIFY((id)mock_autofill_commands_handler_);
  }

  web::WebTaskEnvironment* task_environment() {
    return task_environment_.get();
  }

 protected:
  AutofillBottomSheetTabHelper* CreateTabHelperForWebState(
      web::FakeWebState* web_state) {
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web::ContentWorld content_world =
        AutofillBottomSheetJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    web_state->SetWebFramesManager(content_world, std::move(frames_manager));
    ActorTabHelper::CreateForWebState(web_state);
    AutofillBottomSheetTabHelper::CreateForWebState(web_state);
    return AutofillBottomSheetTabHelper::FromWebState(web_state);
  }

  MockSaveCardBottomSheetModel* StageMockModelInTabHelper(
      AutofillBottomSheetTabHelper* tab_helper,
      bool for_upload) {
    using Variant = std::variant<
        autofill::payments::PaymentsAutofillClient::LocalSaveCardPromptCallback,
        autofill::payments::PaymentsAutofillClient::
            UploadSaveCardPromptCallback,
        autofill::payments::PaymentsAutofillClient::
            CardSaveAndFillDialogCallback>;
    auto model = std::make_unique<MockSaveCardBottomSheetModel>(
        CreateAutofillSaveCardUiInfo(for_upload),
        for_upload
            ? Variant(autofill::payments::PaymentsAutofillClient::
                          UploadSaveCardPromptCallback(base::DoNothing()))
            : Variant(autofill::payments::PaymentsAutofillClient::
                          LocalSaveCardPromptCallback(base::DoNothing())),
        autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions()
            .with_num_strikes(0));
    MockSaveCardBottomSheetModel* model_ptr = model.get();
    tab_helper->ShowSaveCardBottomSheet(std::move(model));
    return model_ptr;
  }

  void TestCommonAttributesOfConsumer(
      FakeSaveCardBottomSheetConsumer* consumer) {
    ASSERT_NE(nil, consumer.aboveTitleImage);
    EXPECT_NSEQ(base::SysUTF16ToNSString(model_->logo_icon_description()),
                consumer.aboveTitleImageDescription);
    EXPECT_NSEQ(base::SysUTF16ToNSString(model_->title()), consumer.title);
    EXPECT_NSEQ(base::SysUTF16ToNSString(model_->subtitle()),
                consumer.subtitle);
    EXPECT_NSEQ(base::SysUTF16ToNSString(model_->accept_button_text()),
                consumer.acceptActionText);
    EXPECT_NSEQ(base::SysUTF16ToNSString(model_->cancel_button_text()),
                consumer.cancelActionText);
    EXPECT_NSEQ(base::SysUTF16ToNSString(model_->card_name_last_four_digits()),
                consumer.cardNameAndLastFourDigits);
    EXPECT_NSEQ(base::SysUTF16ToNSString(model_->card_expiry_date()),
                consumer.expiryDate);
    EXPECT_NSEQ(
        base::SysUTF16ToNSString(model_->card_accessibility_description()),
        consumer.cardAccessibilityLabel);
    ASSERT_NE(nil, consumer.issuerIcon);
  }

  std::unique_ptr<web::WebTaskEnvironment> task_environment_;
  id<AutofillCommands> mock_autofill_commands_handler_;
  raw_ptr<MockSaveCardBottomSheetModel> model_ = nil;
  SaveCardBottomSheetMediator* mediator_ = nil;
  id<SaveCardBottomSheetConsumer> mock_consumer_ =
      OCMProtocolMock(@protocol(SaveCardBottomSheetConsumer));
};

TEST_F(SaveCardBottomSheetMediatorTest, SetConsumer) {
  base::HistogramTester histogram_tester;

  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator_.consumer = consumer;
  TestCommonAttributesOfConsumer(consumer);
  NSArray<AutofillLegalMessageLine*>* messages =
      [AutofillLegalMessageLine convertFrom:model_->legal_messages()];
  for (NSUInteger index = 0; index < [messages count]; index++) {
    EXPECT_NSEQ(messages[index].messageText,
                (consumer.legalMessages[index]).messageText);
    EXPECT_NSEQ(messages[index].linkRanges,
                (consumer.legalMessages[index]).linkRanges);
    EXPECT_EQ(messages[index].linkURLs,
              (consumer.legalMessages[index]).linkURLs);
  }

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptOfferBaseHistogram,
                    ".Server.BottomSheet", kSavingWithoutCvcSuffix}),
      SaveCardPromptOffer::kShown,
      /*expected_count=*/1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptOfferBaseHistogram,
                    ".Server.BottomSheet.NumStrikes.0.NoFixFlow",
                    kSavingWithoutCvcSuffix}),
      SaveCardPromptOffer::kShown,
      /*expected_count=*/1);

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kShown,
      /*expected_count=*/1);
}

// Test that mediator provides logoType and logoAccessibilityLabel as a data
// source for upload save bottomsheet.
TEST_F(SaveCardBottomSheetMediatorTest, DataSource) {
  EXPECT_EQ(kGoogleWalletLogo, mediator_.logoType);
  EXPECT_NSEQ(base::SysUTF16ToNSString(l10n_util::GetStringUTF16(
                  IDS_AUTOFILL_GOOGLE_WALLET_LOGO_ACCESSIBLE_NAME)),
              mediator_.logoAccessibilityLabel);
}

// Test that `OnAccepted` is called on the model when bottomsheet is accepted.
TEST_F(SaveCardBottomSheetMediatorTest, OnAccept) {
  EXPECT_CALL(*model_, OnAccepted());
  EXPECT_CALL(*model_, OnCanceled()).Times(0);
  [mediator_ didAccept];
}

// Test that pushing accept button calls the consumer to show the loading state.
TEST_F(SaveCardBottomSheetMediatorTest, OnAcceptShowLoadingState) {
  mediator_.consumer = mock_consumer_;

  OCMExpect([mock_consumer_
      showLoadingStateWithAccessibilityLabel:[OCMArg checkWithBlock:^BOOL(
                                                         NSString* label) {
        EXPECT_NSEQ(label, @"Loading description");
        return YES;
      }]]);

  [mediator_ didAccept];

  EXPECT_OCMOCK_VERIFY((id)mock_consumer_);
}

// Test that pushing accept button logs bottomsheet result `kAccepted` and
// loading shown.
TEST_F(SaveCardBottomSheetMediatorTest,
       OnAcceptLogs_AcceptedMetricAndLoadingShown) {
  base::HistogramTester histogram_tester;

  [mediator_ didAccept];

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kAccepted,
      /*expected_count=*/1);
  histogram_tester.ExpectUniqueSample(kCreditCardUploadLoadingShownPrefix, true,
                                      1);
}

// Test that successful credit card upload completion calls the consumer to show
// the confirmation state.
TEST_F(SaveCardBottomSheetMediatorTest, OnSuccessShowConfirmationState) {
  mediator_.consumer = mock_consumer_;

  OCMExpect([mock_consumer_ showConfirmationState]);
  [mediator_ onCreditCardUploadCompleted:YES];

  EXPECT_OCMOCK_VERIFY((id)mock_consumer_);
}

// Test that on successful credit card upload completion, loading result
// `kNotInteracted` and success confirmation shown is logged.
TEST_F(SaveCardBottomSheetMediatorTest,
       OnSuccessLogs_LoadingResultAndConfirmationShown) {
  base::HistogramTester histogram_tester;

  [mediator_ onCreditCardUploadCompleted:YES];

  histogram_tester.ExpectUniqueSample(
      kCreditCardUploadLoadingResultPrefix,
      LegacySaveCardPromptResult::kNotInteracted, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kCreditCardUploadSuccessConfirmationShownPrefix, ".CardUploaded"}),
      /*is_shown=*/true, 1);
}

// Test that unsuccessful credit card upload completion dismisses the
// bottomsheet.
TEST_F(SaveCardBottomSheetMediatorTest, OnFailureDismissBottomSheet) {
  mediator_.consumer = mock_consumer_;

  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  OCMReject([mock_consumer_ showConfirmationState]);
  OCMExpect([mock_autofill_commands_handler_ dismissSaveCardBottomSheet]);
  [mediator_ onCreditCardUploadCompleted:NO];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);

  EXPECT_OCMOCK_VERIFY((id)mock_consumer_);
}

// Test that on unsuccessful credit card upload completion, loading result
// `kNotInteracted` is logged.
TEST_F(SaveCardBottomSheetMediatorTest, OnFailureLogs_LoadingResult) {
  base::HistogramTester histogram_tester;

  [mediator_ onCreditCardUploadCompleted:NO];

  histogram_tester.ExpectUniqueSample(
      kCreditCardUploadLoadingResultPrefix,
      LegacySaveCardPromptResult::kNotInteracted, 1);
}

// Tests that bottomsheet is auto-dismissed when the timer for confirmation
// state times out.
TEST_F(SaveCardBottomSheetMediatorTest, ConfirmationAutoDismissed_OnTimeOut) {
  mediator_.consumer = mock_consumer_;

  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  OCMExpect([mock_consumer_ showConfirmationState]);
  [mediator_ onCreditCardUploadCompleted:YES];

  OCMExpect([mock_autofill_commands_handler_ dismissSaveCardBottomSheet]);
  task_environment()->FastForwardBy(kConfirmationDismissDelay);
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that bottomsheet is not auto-dismissed before the timer for
// confirmation state times out.
TEST_F(SaveCardBottomSheetMediatorTest,
       ConfirmationNotAutoDismissed_BeforeTimeout) {
  mediator_.consumer = mock_consumer_;

  OCMExpect([mock_consumer_ showConfirmationState]);
  [mediator_ onCreditCardUploadCompleted:YES];

  OCMReject([mock_autofill_commands_handler_ dismissSaveCardBottomSheet]);

  // Advance timer slightly less than the actual timeout duration i.e
  // `kConfirmationDismissDelay`.
  task_environment()->FastForwardBy(kConfirmationDismissDelay * 0.99);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that disconnecting the mediator while the confirmation state timer is
// running cancels the timer so it does not auto-dismiss after teardown.
TEST_F(SaveCardBottomSheetMediatorTest,
       DisconnectStopsAutoDismissConfirmationTimer) {
  mediator_.consumer = mock_consumer_;

  OCMExpect([mock_consumer_ showConfirmationState]);
  [mediator_ onCreditCardUploadCompleted:YES];

  model_ = nullptr;
  [mediator_ disconnect];

  OCMReject([mock_autofill_commands_handler_ dismissSaveCardBottomSheet]);
  task_environment()->FastForwardBy(kConfirmationDismissDelay);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Test that on bottomsheet's autodismissal due to timeout in confirmation
// state, confirmation result `kNotInteracted` is logged.
TEST_F(SaveCardBottomSheetMediatorTest,
       OnConfirmationAutoDismissedLogs_ConfirmationResult) {
  base::HistogramTester histogram_tester;

  [mediator_ onCreditCardUploadCompleted:YES];
  // Advance timer by the actual timeout duration for bottomsheet to be
  // autodismissed.
  task_environment()->FastForwardBy(kConfirmationDismissDelay);

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kCreditCardUploadSuccessConfirmationResultPrefix, ".CardUploaded"}),
      LegacySaveCardPromptResult::kNotInteracted, 1);
}

// Test that `OnCanceled` is called on the model and bottomsheet is dismissed
// when cancel button is pressed.
TEST_F(SaveCardBottomSheetMediatorTest, OnCancel) {
  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  EXPECT_CALL(*model_, OnCanceled());
  EXPECT_CALL(*model_, OnAccepted()).Times(0);
  OCMExpect([mock_autofill_commands_handler_ dismissSaveCardBottomSheet]);
  [mediator_ didCancel];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);
}

// Test that pushing cancel button logs bottomsheet result `kDenied`.
TEST_F(SaveCardBottomSheetMediatorTest, OnCancelLogs_DeniedMetric) {
  base::HistogramTester histogram_tester;

  [mediator_ didCancel];

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kDenied,
      /*expected_count=*/1);
}

// Test that `OnCanceled` is called on the model when bottomsheet is dismissed
// due to link clicked in the offer state.
TEST_F(SaveCardBottomSheetMediatorTest,
       BottomSheetDismissed_OnLinkClicked_InOfferState) {
  EXPECT_EQ(model_->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kOffered);
  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  EXPECT_CALL(*model_, OnCanceled());
  [mediator_ onBottomSheetDismissedWithLinkClicked:YES];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);
}

// Test that bottomsheet dismissal in offer state due to link click logs
// bottomsheet result `kLinkClicked`.
TEST_F(SaveCardBottomSheetMediatorTest,
       LogBottomSheetDismissed_OnLinkClicked_InOfferState) {
  base::HistogramTester histogram_tester;

  EXPECT_EQ(model_->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kOffered);
  [mediator_ onBottomSheetDismissedWithLinkClicked:YES];

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kLinkClicked,
      /*expected_count=*/1);
}

// Tests that when `kAutofillReshowSavePromptOnTabReturn` is enabled, tapping a
// legal link sets dismissing and suppresses cancellation and prompt result
// metric logging, preserving the model for reshow.
TEST_F(
    SaveCardBottomSheetMediatorTest,
    BottomSheetDismissed_OnLinkClicked_WhenReshowFeatureEnabled_SuppressesCancellation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kAutofillReshowSavePromptOnTabReturn);
  base::HistogramTester histogram_tester;

  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageMockModelInTabHelper(tab_helper, /*for_upload=*/true);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];

  EXPECT_EQ(model_ptr->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kOffered);
  EXPECT_EQ([mediator isDismissingForTesting], NO);
  EXPECT_CALL(*model_ptr, OnCanceled()).Times(0);

  [mediator onBottomSheetDismissedWithLinkClicked:YES];

  EXPECT_EQ([mediator isDismissingForTesting], YES);
  histogram_tester.ExpectTotalCount(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      0);

  [mediator disconnect];
  EXPECT_EQ(tab_helper->GetSaveCardBottomSheetModel(), model_ptr);
  std::ignore = tab_helper->TakeSaveCardBottomSheetModel();
}

// Tests that when `kAutofillReshowSavePromptOnTabReturn` is enabled, swiping
// down to dismiss the bottom sheet calls `OnCanceled()` on the model.
TEST_F(SaveCardBottomSheetMediatorTest,
       BottomSheetDismissed_OnSwiped_WhenReshowFeatureEnabled_CallsOnCanceled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kAutofillReshowSavePromptOnTabReturn);
  base::HistogramTester histogram_tester;

  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageMockModelInTabHelper(tab_helper, /*for_upload=*/true);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];

  EXPECT_EQ(model_ptr->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kOffered);
  EXPECT_EQ([mediator isDismissingForTesting], NO);
  EXPECT_CALL(*model_ptr, OnCanceled()).Times(1);

  [mediator onBottomSheetDismissedWithLinkClicked:NO];

  EXPECT_EQ([mediator isDismissingForTesting], YES);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kSwiped,
      /*expected_count=*/1);

  [mediator disconnect];
  EXPECT_EQ(tab_helper->GetSaveCardBottomSheetModel(), nullptr);
}

// Tests that when `kAutofillReshowSavePromptOnTabReturn` is enabled, setting
// the consumer logs `kShown` strictly once and marks the model as having been
// shown. Subsequent consumer connections (e.g. on prompt reshow) do not log
// `kShown` again.
TEST_F(SaveCardBottomSheetMediatorTest,
       SetConsumer_WhenReshowFeatureEnabled_LogsShownStrictlyOnce) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kAutofillReshowSavePromptOnTabReturn);
  base::HistogramTester histogram_tester;

  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageMockModelInTabHelper(tab_helper, /*for_upload=*/true);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];

  EXPECT_FALSE(model_ptr->has_been_shown());

  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator.consumer = consumer;

  EXPECT_TRUE(model_ptr->has_been_shown());
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kShown,
      /*expected_count=*/1);

  // Re-setting consumer (simulating reshow or view recreation) does not re-log
  // kShown.
  FakeSaveCardBottomSheetConsumer* consumer2 =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator.consumer = consumer2;

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kShown,
      /*expected_count=*/1);

  [mediator disconnect];
  EXPECT_EQ(tab_helper->GetSaveCardBottomSheetModel(), nullptr);
}

// Tests that when `kAutofillReshowSavePromptOnTabReturn` is enabled and the
// mediator is initialized with the tab helper, `didAccept` borrows the model,
// calls `OnAccepted()`, and logs `kAccepted`.
TEST_F(SaveCardBottomSheetMediatorTest,
       InitWithTabHelper_DidAcceptInvokesOnAccepted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kAutofillReshowSavePromptOnTabReturn);
  base::HistogramTester histogram_tester;

  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageMockModelInTabHelper(tab_helper, /*for_upload=*/false);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];

  EXPECT_CALL(*model_ptr, OnAccepted()).Times(1);
  EXPECT_NE(tab_helper->GetSaveCardBottomSheetModel(), nullptr);
  [mediator didAccept];
  EXPECT_NE(tab_helper->GetSaveCardBottomSheetModel(), nullptr);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptResultIOSPrefixForLocalSave,
                    kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kAccepted,
      /*expected_count=*/1);

  [mediator disconnect];
  EXPECT_EQ(tab_helper->GetSaveCardBottomSheetModel(), nullptr);
}

// Tests that when `kAutofillReshowSavePromptOnTabReturn` is enabled and the
// mediator is initialized with the tab helper, `didTapSave` borrows the model
// from the tab helper, calls `OnUpdatedAndAcceptedForSaveAndFill`, and
// `disconnect` cleans up the model.
TEST_F(SaveCardBottomSheetMediatorTest,
       InitWithTabHelper_DidTapSaveInvokesOnUpdatedAndAcceptedForSaveAndFill) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kAutofillReshowSavePromptOnTabReturn);

  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageMockModelInTabHelper(tab_helper, /*for_upload=*/false);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];

  EXPECT_CALL(*model_ptr, OnUpdatedAndAcceptedForSaveAndFill(testing::_))
      .Times(1);
  EXPECT_NE(tab_helper->GetSaveCardBottomSheetModel(), nullptr);
  [mediator didTapSave];
  EXPECT_NE(tab_helper->GetSaveCardBottomSheetModel(), nullptr);

  [mediator disconnect];
  EXPECT_EQ(tab_helper->GetSaveCardBottomSheetModel(), nullptr);
}

// Tests that when `kAutofillReshowSavePromptOnTabReturn` is enabled and
// dismissal is triggered by a legal link click, `disconnect` leaves the model
// pending in the tab helper so it can be reshown upon tab return.
TEST_F(SaveCardBottomSheetMediatorTest,
       InitWithTabHelper_DismissWithLinkClickedLeavesModelPending) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kAutofillReshowSavePromptOnTabReturn);

  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageMockModelInTabHelper(tab_helper, /*for_upload=*/false);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];

  [mediator onBottomSheetDismissedWithLinkClicked:YES];
  [mediator disconnect];

  EXPECT_EQ(tab_helper->GetSaveCardBottomSheetModel(), model_ptr);

  // Clean up model from tab helper.
  std::ignore = tab_helper->TakeSaveCardBottomSheetModel();
}

// Test that `OnCanceled` is called on the model when bottomsheet is dismissed
// on being swiped in offer state.
TEST_F(SaveCardBottomSheetMediatorTest,
       BottomSheetDismissed_OnSwiped_InOfferState) {
  EXPECT_EQ(model_->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kOffered);
  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  EXPECT_CALL(*model_, OnCanceled());
  [mediator_ onBottomSheetDismissedWithLinkClicked:NO];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);
}

// Test that bottomsheet dismissal in offer state due to being swiped logs
// bottomsheet result `kSwiped`.
TEST_F(SaveCardBottomSheetMediatorTest,
       LogBottomSheetDismissed_OnSwiped_InOfferState) {
  base::HistogramTester histogram_tester;

  EXPECT_EQ(model_->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kOffered);
  [mediator_ onBottomSheetDismissedWithLinkClicked:NO];

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kSwiped,
      /*expected_count=*/1);
}

// Test that `onBottomSheetDismissedWithLinkClicked` is a no-op when bottomsheet
// is already dismissing and bottomsheet result is not logged again.
TEST_F(SaveCardBottomSheetMediatorTest,
       DoNotLogBottomSheetDismissedAgain_IfAlreadyDismissing) {
  base::HistogramTester histogram_tester;

  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  EXPECT_CALL(*model_, OnCanceled());
  [mediator_ didCancel];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);
  EXPECT_EQ(model_->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kOffered);

  // Pressing `No thanks` cancel button logs bottomsheet result `kDenied`.
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kDenied,
      /*expected_count=*/1);

  // Verify `onBottomSheetDismissedWithLinkClicked` doesn't call `OnCanceled` on
  // the model again and bottomsheet result is not logged.
  EXPECT_CALL(*model_, OnCanceled()).Times(0);
  [mediator_ onBottomSheetDismissedWithLinkClicked:NO];

  histogram_tester.ExpectBucketCount(
      base::StrCat(
          {kSaveCreditCardPromptResultIOSPrefix, kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kSwiped,
      /*expected_count=*/0);
}

// Test that bottomsheet dismissal in progress state is logged with loading
// result `kClosed`.
TEST_F(SaveCardBottomSheetMediatorTest,
       BottomSheetDismissedInProgressStateLogs_LoadingResult) {
  base::HistogramTester histogram_tester;

  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  EXPECT_CALL(*model_, OnAccepted()).WillOnce([&]() {
    model_->SetSaveCardStateForTesting(
        autofill::SaveCardBottomSheetModel::SaveCardState::kSaveInProgress);
  });
  [mediator_ didAccept];

  [mediator_ onBottomSheetDismissedWithLinkClicked:NO];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);

  histogram_tester.ExpectUniqueSample(kCreditCardUploadLoadingResultPrefix,
                                      LegacySaveCardPromptResult::kClosed,
                                      /*expected_count=*/1);
}

// Test that bottomsheet dismissal before timeout in confirmation state is
// logged with confirmation result `kClosed`.
TEST_F(SaveCardBottomSheetMediatorTest,
       BottomSheetDismissedBeforeTimeoutInSuccessStateLogs_ConfirmationResult) {
  base::HistogramTester histogram_tester;

  // Calling SaveCardBottomSheetModel::CreditCardUploadCompleted to update
  // model's state to SaveCardState::kSaved.
  model_->CreditCardUploadCompleted(
      /*card_saved=*/true,
      /*on_confirmation_closed_callback=*/base::DoNothing());
  EXPECT_EQ(model_->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kSaved);

  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  [mediator_ onCreditCardUploadCompleted:YES];
  [mediator_ onBottomSheetDismissedWithLinkClicked:NO];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kCreditCardUploadSuccessConfirmationResultPrefix, ".CardUploaded"}),
      LegacySaveCardPromptResult::kClosed, 1);
}

// Tests that `saveAndFillWithCardNumber` calls the corresponding
// method on the model.
TEST_F(SaveCardBottomSheetMediatorTest, OnUpdatedAndAcceptedForSaveAndFill) {
  // Expect the model to receive the call with the correct details.
  EXPECT_CALL(
      *model_,
      OnUpdatedAndAcceptedForSaveAndFill(testing::AllOf(
          testing::Field(&autofill::payments::PaymentsAutofillClient::
                             UserProvidedCardSaveAndFillDetails::card_number,
                         u"5555555555554444"),
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::cardholder_name,
              u"John Doe"),
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::expiration_date_month,
              kExpirationMonth),
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::expiration_date_year,
              kExpirationYear),
          testing::Field(&autofill::payments::PaymentsAutofillClient::
                             UserProvidedCardSaveAndFillDetails::security_code,
                         testing::Optional(std::u16string(kCVC))),
          testing::Field(&autofill::payments::PaymentsAutofillClient::
                             UserProvidedCardSaveAndFillDetails::nickname,
                         testing::Optional(std::u16string(u"My Test Card"))))));

  [mediator_ didUpdateValue:@"5555555555554444"
                   forField:AutofillCreditCardUIType::kNumber];
  [mediator_ didUpdateValue:@"122030"
                   forField:AutofillCreditCardUIType::kExpMonth];
  [mediator_ didUpdateValue:@"John Doe"
                   forField:AutofillCreditCardUIType::kFullName];
  [mediator_ didUpdateValue:base::SysUTF16ToNSString(kCVC)
                   forField:AutofillCreditCardUIType::kSecurityCode];
  [mediator_ didUpdateValue:@"My Test Card"
                   forField:AutofillCreditCardUIType::kNickname];

  [mediator_ didTapSave];
}

TEST_F(SaveCardBottomSheetMediatorTest,
       OnUpdatedAndAcceptedForSaveAndFill_SingleDigitMonth) {
  // Expect the model to receive the call with the correct details.
  EXPECT_CALL(
      *model_,
      OnUpdatedAndAcceptedForSaveAndFill(testing::AllOf(
          testing::Field(&autofill::payments::PaymentsAutofillClient::
                             UserProvidedCardSaveAndFillDetails::card_number,
                         u"5555555555554444"),
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::cardholder_name,
              u"John Doe"),
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::expiration_date_month,
              u"1"),
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::expiration_date_year,
              u"2025"),
          testing::Field(&autofill::payments::PaymentsAutofillClient::
                             UserProvidedCardSaveAndFillDetails::security_code,
                         testing::Optional(std::u16string(kCVC))),
          testing::Field(&autofill::payments::PaymentsAutofillClient::
                             UserProvidedCardSaveAndFillDetails::nickname,
                         testing::Optional(std::u16string(u"My Test Card"))))));

  [mediator_ didUpdateValue:@"5555555555554444"
                   forField:AutofillCreditCardUIType::kNumber];
  [mediator_ didUpdateValue:@"1/2025"
                   forField:AutofillCreditCardUIType::kExpMonth];
  [mediator_ didUpdateValue:@"John Doe"
                   forField:AutofillCreditCardUIType::kFullName];
  [mediator_ didUpdateValue:base::SysUTF16ToNSString(kCVC)
                   forField:AutofillCreditCardUIType::kSecurityCode];
  [mediator_ didUpdateValue:@"My Test Card"
                   forField:AutofillCreditCardUIType::kNickname];

  [mediator_ didTapSave];
}

// Tests that Save receives month "03" and year "29" from "03/29".
TEST_F(SaveCardBottomSheetMediatorTest,
       OnUpdatedAndAcceptedForSaveAndFill_ZeroPaddedMonth) {
  EXPECT_CALL(
      *model_,
      OnUpdatedAndAcceptedForSaveAndFill(testing::AllOf(
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::expiration_date_month,
              u"03"),
          testing::Field(
              &autofill::payments::PaymentsAutofillClient::
                  UserProvidedCardSaveAndFillDetails::expiration_date_year,
              u"29"))));

  [mediator_ didUpdateValue:@"03/29"
                   forField:AutofillCreditCardUIType::kExpMonth];
  [mediator_ didTapSave];
}

TEST_F(SaveCardBottomSheetMediatorTest, UpdateSaveButtonStatus) {
  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator_.consumer = consumer;

  EXPECT_FALSE(consumer.saveButtonEnabled);

  [mediator_ didUpdateValue:base::SysUTF16ToNSString(kCardNumber)
                   forField:AutofillCreditCardUIType::kNumber];
  [mediator_ didUpdateValue:@"122029"
                   forField:AutofillCreditCardUIType::kExpMonth];
  [mediator_ didUpdateValue:base::SysUTF16ToNSString(kCVC)
                   forField:AutofillCreditCardUIType::kSecurityCode];
  [mediator_ didUpdateValue:@"Card"
                   forField:AutofillCreditCardUIType::kNickname];

  EXPECT_TRUE(consumer.saveButtonEnabled);
}

class SaveCardBottomSheetMediatorTestForLocalSave
    : public SaveCardBottomSheetMediatorTest {
 public:
  SaveCardBottomSheetMediatorTestForLocalSave()
      : SaveCardBottomSheetMediatorTest(/*for_upload=*/false) {}
};

TEST_F(SaveCardBottomSheetMediatorTestForLocalSave, SetConsumer) {
  base::HistogramTester histogram_tester;

  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator_.consumer = consumer;
  TestCommonAttributesOfConsumer(consumer);
  ASSERT_EQ(nil, consumer.legalMessages);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptOfferBaseHistogram,
                    ".Local.BottomSheet", kSavingWithoutCvcSuffix}),
      SaveCardPromptOffer::kShown,
      /*expected_count=*/1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptOfferBaseHistogram,
                    ".Local.BottomSheet.NumStrikes.0.NoFixFlow",
                    kSavingWithoutCvcSuffix}),
      SaveCardPromptOffer::kShown,
      /*expected_count=*/1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptResultIOSPrefixForLocalSave,
                    kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kShown,
      /*expected_count=*/1);
}

// Test that mediator provides logoType and logoAccessibilityLabel as a data
// source for local save bottomsheet.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave, DataSource) {
  EXPECT_EQ(kChromeLogo, mediator_.logoType);
  EXPECT_NSEQ(base::SysUTF16ToNSString(l10n_util::GetStringUTF16(
                  IDS_AUTOFILL_CHROME_LOGO_ACCESSIBLE_NAME)),
              mediator_.logoAccessibilityLabel);
}

// Test that `OnAccepted` is called on the model when bottomsheet is accepted
// for local save.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave, OnAccept) {
  EXPECT_CALL(*model_, OnAccepted());
  EXPECT_CALL(*model_, OnCanceled()).Times(0);
  [mediator_ didAccept];
}

// Test that pushing accept button logs bottomsheet result `kAccepted` for local
// save.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave,
       OnAcceptLogs_AcceptedMetric) {
  base::HistogramTester histogram_tester;

  [mediator_ didAccept];

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptResultIOSPrefixForLocalSave,
                    kSavingWithoutCvcSuffix}),
      SaveCreditCardPromptResultIOS::kAccepted,
      /*expected_count=*/1);
}

// Test that pushing accept button does not show the loading state for local
// save.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave,
       OnAcceptDoNotShowLoadingState) {
  base::HistogramTester histogram_tester;
  mediator_.consumer = mock_consumer_;

  OCMReject(
      [mock_consumer_ showLoadingStateWithAccessibilityLabel:[OCMArg any]]);
  [mediator_ didAccept];

  EXPECT_OCMOCK_VERIFY((id)mock_consumer_);

  histogram_tester.ExpectUniqueSample(kCreditCardUploadLoadingShownPrefix, true,
                                      /*expected_count=*/0);
}

// Test that pushing accept button shows the confirmation state for local save.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave,
       OnAcceptShowConfirmationState) {
  base::HistogramTester histogram_tester;
  mediator_.consumer = mock_consumer_;

  OCMExpect([mock_consumer_ showConfirmationState]);
  [mediator_ didAccept];

  EXPECT_OCMOCK_VERIFY((id)mock_consumer_);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kCreditCardUploadSuccessConfirmationShownPrefix,
                    ".CardNotUploaded"}),
      /*is_shown=*/true, 1);
}

// Test that local save bottomsheet is auto-dismissed when the timer for
// confirmation state times out.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave,
       ConfirmationAutoDismissed_OnTimeOut) {
  mediator_.consumer = mock_consumer_;

  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  OCMExpect([mock_consumer_ showConfirmationState]);
  [mediator_ didAccept];

  OCMExpect([mock_autofill_commands_handler_ dismissSaveCardBottomSheet]);
  task_environment()->FastForwardBy(kConfirmationDismissDelay);
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Test that on local save bottomsheet's autodismissal due to timeout in
// confirmation state, confirmation result `kNotInteracted` is logged.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave,
       OnConfirmationAutoDismissedLogs_ConfirmationResult) {
  base::HistogramTester histogram_tester;

  [mediator_ didAccept];
  // Advance timer by the actual timeout duration for bottomsheet to be
  // autodismissed.
  task_environment()->FastForwardBy(kConfirmationDismissDelay);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kCreditCardUploadSuccessConfirmationResultPrefix,
                    ".CardNotUploaded"}),
      LegacySaveCardPromptResult::kNotInteracted, 1);
}

// Test that local save bottomsheet dismissal before timeout in confirmation
// state is logged with confirmation result `kClosed`.
TEST_F(SaveCardBottomSheetMediatorTestForLocalSave,
       BottomSheetDismissedBeforeTimeoutInSuccessStateLogs_ConfirmationResult) {
  base::HistogramTester histogram_tester;

  EXPECT_EQ([mediator_ isDismissingForTesting], NO);
  EXPECT_CALL(*model_, OnAccepted()).WillOnce([&]() {
    model_->SetSaveCardStateForTesting(
        autofill::SaveCardBottomSheetModel::SaveCardState::kSaved);
  });
  [mediator_ didAccept];
  EXPECT_EQ(model_->save_card_state(),
            autofill::SaveCardBottomSheetModel::SaveCardState::kSaved);
  [mediator_ onBottomSheetDismissedWithLinkClicked:NO];
  EXPECT_EQ([mediator_ isDismissingForTesting], YES);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kCreditCardUploadSuccessConfirmationResultPrefix,
                    ".CardNotUploaded"}),
      LegacySaveCardPromptResult::kClosed, 1);
}

// Test that actionType returns kSaveScanAndFill when initialized for scan and
// fill.
TEST_F(SaveCardBottomSheetMediatorTest, ActionTypeForScanAndFill) {
  using Variant = std::variant<
      autofill::payments::PaymentsAutofillClient::LocalSaveCardPromptCallback,
      autofill::payments::PaymentsAutofillClient::UploadSaveCardPromptCallback,
      autofill::payments::PaymentsAutofillClient::
          CardSaveAndFillDialogCallback>;

  std::unique_ptr<autofill::SaveCardBottomSheetModel> model =
      std::make_unique<MockSaveCardBottomSheetModel>(
          CreateAutofillSaveCardUiInfo(/*for_upload=*/false),
          Variant(static_cast<autofill::payments::PaymentsAutofillClient::
                                  CardSaveAndFillDialogCallback>(
              base::DoNothing())),
          autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions()
              .with_num_strikes(0));

  SaveCardBottomSheetMediator* scan_and_fill_mediator =
      [[SaveCardBottomSheetMediator alloc]
                  initWithUIModel:std::move(model)
          autofillCommandsHandler:mock_autofill_commands_handler_];

  EXPECT_EQ([scan_and_fill_mediator actionType],
            SaveCardActionType::kSaveScanAndFill);

  [scan_and_fill_mediator disconnect];
}

class SaveCardBottomSheetMediatorMetricsTestWithCardSaveType
    : public SaveCardBottomSheetMediatorTest,
      public testing::WithParamInterface<
          autofill::payments::PaymentsAutofillClient::CardSaveType> {
 public:
  SaveCardBottomSheetMediatorMetricsTestWithCardSaveType()
      : SaveCardBottomSheetMediatorTest(/*for_upload=*/true) {}

 protected:
  std::string_view CardSaveTypeToMetricSuffix(
      autofill::payments::PaymentsAutofillClient::CardSaveType save_type) {
    return save_type == autofill::payments::PaymentsAutofillClient::
                            CardSaveType::kCardSaveWithCvc
               ? ".SavingWithCvc"
               : ".SavingWithoutCvc";
  }
};

TEST_P(SaveCardBottomSheetMediatorMetricsTestWithCardSaveType,
       LogPromptOfferMetric) {
  autofill::payments::PaymentsAutofillClient::CardSaveType save_type =
      GetParam();

  // Create a new model and mediator with the specific options for this test.
  auto model = std::make_unique<MockSaveCardBottomSheetModel>(
      CreateAutofillSaveCardUiInfo(/*for_upload=*/true),
      autofill::payments::PaymentsAutofillClient::UploadSaveCardPromptCallback(
          base::DoNothing()),
      std::move(
          autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions()
              .with_num_strikes(0)
              .with_card_save_type(save_type)));
  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
              initWithUIModel:std::move(model)
      autofillCommandsHandler:mock_autofill_commands_handler_];

  base::HistogramTester histogram_tester;

  // Setting the consumer triggers the metric for the "Shown" event.
  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator.consumer = consumer;

  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.SaveCreditCardPromptOffer.IOS",
                    ".Server.BottomSheet",
                    CardSaveTypeToMetricSuffix(save_type)}),
      SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.SaveCreditCardPromptOffer.IOS",
                    ".Server.BottomSheet.NumStrikes.0.NoFixFlow",
                    CardSaveTypeToMetricSuffix(save_type)}),
      SaveCardPromptOffer::kShown, 1);

  [mediator disconnect];
}

TEST_P(SaveCardBottomSheetMediatorMetricsTestWithCardSaveType,
       SetConsumerLogsShownMetric) {
  autofill::payments::PaymentsAutofillClient::CardSaveType save_type =
      GetParam();

  // Create a new model and mediator with the specific options for this test.
  auto model = std::make_unique<MockSaveCardBottomSheetModel>(
      CreateAutofillSaveCardUiInfo(/*for_upload=*/true),
      autofill::payments::PaymentsAutofillClient::UploadSaveCardPromptCallback(
          base::DoNothing()),
      std::move(
          autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions()
              .with_num_strikes(0)
              .with_card_save_type(save_type)));
  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
              initWithUIModel:std::move(model)
      autofillCommandsHandler:mock_autofill_commands_handler_];

  base::HistogramTester histogram_tester;

  // Setting the consumer triggers the metric for the "Shown" event.
  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator.consumer = consumer;

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSaveCreditCardPromptResultIOSPrefix,
                    CardSaveTypeToMetricSuffix(save_type)}),
      SaveCreditCardPromptResultIOS::kShown,
      /*expected_count=*/1);

  [mediator disconnect];
}

INSTANTIATE_TEST_SUITE_P(
    SaveCardBottomSheetMediatorTest,
    SaveCardBottomSheetMediatorMetricsTestWithCardSaveType,
    testing::Values(
        autofill::payments::PaymentsAutofillClient::CardSaveType::kCardSaveOnly,
        autofill::payments::PaymentsAutofillClient::CardSaveType::
            kCardSaveWithCvc));

class SaveCardBottomSheetMediatorTestForSaveScanAndFill
    : public SaveCardBottomSheetMediatorTest {
 public:
  SaveCardBottomSheetMediatorTestForSaveScanAndFill()
      : SaveCardBottomSheetMediatorTest(/*for_upload=*/true) {
    // Re-initialize model and mediator with CardSaveAndFillDialogCallback.
    model_ = nullptr;
    [mediator_ disconnect];

    using Variant = std::variant<
        autofill::payments::PaymentsAutofillClient::LocalSaveCardPromptCallback,
        autofill::payments::PaymentsAutofillClient::
            UploadSaveCardPromptCallback,
        autofill::payments::PaymentsAutofillClient::
            CardSaveAndFillDialogCallback>;

    std::unique_ptr<MockSaveCardBottomSheetModel> model =
        std::make_unique<MockSaveCardBottomSheetModel>(
            CreateAutofillSaveCardUiInfo(/*for_upload=*/true),
            Variant(static_cast<autofill::payments::PaymentsAutofillClient::
                                    CardSaveAndFillDialogCallback>(
                base::DoNothing())),
            autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions()
                .with_num_strikes(0));
    model_ = model.get();
    mediator_ = [[SaveCardBottomSheetMediator alloc]
                initWithUIModel:std::move(model)
        autofillCommandsHandler:mock_autofill_commands_handler_];
  }

  // Hands a Scan and Save model to `tab_helper` and returns a non-owning
  // pointer that is valid while `tab_helper` holds the model.
  MockSaveCardBottomSheetModel* StageScanSaveAndFillModelInTabHelper(
      AutofillBottomSheetTabHelper* tab_helper) {
    auto model = std::make_unique<MockSaveCardBottomSheetModel>(
        CreateAutofillSaveCardUiInfo(/*for_upload=*/true),
        autofill::payments::PaymentsAutofillClient::
            CardSaveAndFillDialogCallback(base::DoNothing()),
        autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions());
    MockSaveCardBottomSheetModel* model_ptr = model.get();
    tab_helper->ShowSaveCardBottomSheet(std::move(model));
    return model_ptr;
  }
};

TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill, SetConsumer) {
  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator_.consumer = consumer;
  TestCommonAttributesOfConsumer(consumer);

  // Even though the C++ delegate holds CardSaveAndFillDialogCallback (so
  // save_card_delegate()->is_for_upload() is false), the model's
  // is_for_upload() is true because ui_info.is_for_upload is true, so legal
  // messages must be populated.
  NSArray<AutofillLegalMessageLine*>* messages =
      [AutofillLegalMessageLine convertFrom:model_->legal_messages()];
  ASSERT_GT([messages count], 0u);
  for (NSUInteger index = 0; index < [messages count]; index++) {
    EXPECT_NSEQ(messages[index].messageText,
                (consumer.legalMessages[index]).messageText);
  }
}

// Tests that dismissing the Scan and Save sheet via a legal link saves all
// entered fields and scan baselines to the model.
TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill,
       SaveScanSaveAndFillEditStateOnLinkClick) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn,
                                 kAutofillReshowScanCardPromptOnTabReturn},
                                {});
  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageScanSaveAndFillModelInTabHelper(tab_helper);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];
  [mediator didScanCardNumber:base::SysUTF16ToNSString(kScannedCardNumber)
              expirationMonth:base::SysUTF16ToNSString(kScannedExpirationMonth)
               expirationYear:base::SysUTF16ToNSString(kScannedExpirationYear)];
  [mediator didUpdateValue:base::SysUTF16ToNSString(kCardNumber)
                  forField:AutofillCreditCardUIType::kNumber];
  [mediator didUpdateValue:base::SysUTF16ToNSString(kExpirationDate)
                  forField:AutofillCreditCardUIType::kExpMonth];
  [mediator didUpdateValue:base::SysUTF16ToNSString(kCardholderName)
                  forField:AutofillCreditCardUIType::kFullName];
  [mediator didUpdateValue:base::SysUTF16ToNSString(kCVC)
                  forField:AutofillCreditCardUIType::kSecurityCode];
  [mediator didUpdateValue:base::SysUTF16ToNSString(kNickname)
                  forField:AutofillCreditCardUIType::kNickname];
  [mediator onBottomSheetDismissedWithLinkClicked:YES];
  [mediator disconnect];

  ASSERT_TRUE(model_ptr->scan_save_and_fill_edit_state().has_value());
  const autofill::SaveCardBottomSheetModel::ScanSaveAndFillEditState& state =
      *model_ptr->scan_save_and_fill_edit_state();
  EXPECT_EQ(state.card_number, kCardNumber);
  EXPECT_EQ(state.expiration_date, kExpirationDate);
  EXPECT_EQ(state.cardholder_name, kCardholderName);
  EXPECT_EQ(state.cvc, kCVC);
  EXPECT_EQ(state.nickname, kNickname);
  EXPECT_EQ(state.scanned_card_number, kScannedCardNumber);
  EXPECT_EQ(state.scanned_expiration_month, kScannedExpirationMonth);
  EXPECT_EQ(state.scanned_expiration_year, kScannedExpirationYear);
}

// Tests that saved Scan and Save edit state (including scan baselines) on the
// model is restored into the mediator, consumer, save button state, and
// submitted on save.
TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill,
       RestoreScanSaveAndFillEditStateOnTabReturn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn,
                                 kAutofillReshowScanCardPromptOnTabReturn},
                                {});
  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageScanSaveAndFillModelInTabHelper(tab_helper);
  model_ptr->set_scan_save_and_fill_edit_state({
      .card_number = kCardNumber,
      .expiration_date = kExpirationDate,
      .cardholder_name = kCardholderName,
      .cvc = kCVC,
      .nickname = kNickname,
      .scanned_card_number = kScannedCardNumber,
      .scanned_expiration_month = kScannedExpirationMonth,
      .scanned_expiration_year = kScannedExpirationYear,
  });

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];
  EXPECT_TRUE(mediator.hasSavedScanSaveAndFillEditState);

  FakeSaveCardBottomSheetConsumer* consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  mediator.consumer = consumer;

  EXPECT_NSEQ(consumer.restoredCardNumber,
              base::SysUTF16ToNSString(kCardNumber));
  EXPECT_NSEQ(consumer.restoredExpirationDate,
              base::SysUTF16ToNSString(kExpirationDate));
  EXPECT_NSEQ(consumer.restoredCardholderName,
              base::SysUTF16ToNSString(kCardholderName));
  EXPECT_NSEQ(consumer.restoredCVC, base::SysUTF16ToNSString(kCVC));
  EXPECT_NSEQ(consumer.restoredNickname, base::SysUTF16ToNSString(kNickname));
  EXPECT_NSEQ(consumer.restoredScannedCardNumber,
              base::SysUTF16ToNSString(kScannedCardNumber));
  EXPECT_NSEQ(consumer.restoredScannedExpirationMonth,
              base::SysUTF16ToNSString(kScannedExpirationMonth));
  EXPECT_NSEQ(consumer.restoredScannedExpirationYear,
              base::SysUTF16ToNSString(kScannedExpirationYear));
  EXPECT_TRUE(consumer.saveButtonEnabled);

  EXPECT_CALL(
      *model_ptr,
      OnUpdatedAndAcceptedForSaveAndFill(AllOf(
          Field(&autofill::payments::PaymentsAutofillClient::
                    UserProvidedCardSaveAndFillDetails::card_number,
                kCardNumber),
          Field(&autofill::payments::PaymentsAutofillClient::
                    UserProvidedCardSaveAndFillDetails::expiration_date_month,
                kExpirationMonth),
          Field(&autofill::payments::PaymentsAutofillClient::
                    UserProvidedCardSaveAndFillDetails::expiration_date_year,
                kExpirationYear),
          Field(&autofill::payments::PaymentsAutofillClient::
                    UserProvidedCardSaveAndFillDetails::cardholder_name,
                kCardholderName),
          Field(&autofill::payments::PaymentsAutofillClient::
                    UserProvidedCardSaveAndFillDetails::cvc,
                kCVC),
          Field(&autofill::payments::PaymentsAutofillClient::
                    UserProvidedCardSaveAndFillDetails::nickname,
                Optional(std::u16string(kNickname))))));
  [mediator didTapSave];

  [mediator disconnect];
}

// Tests that dismissing an empty manual Scan and Save sheet via a legal link
// still records saved state so tab return skips the scanner.
TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill,
       SaveAndRestoreEmptyScanSaveAndFillEditStateOnLinkClick) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn,
                                 kAutofillReshowScanCardPromptOnTabReturn},
                                {});
  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  StageScanSaveAndFillModelInTabHelper(tab_helper);

  SaveCardBottomSheetMediator* first_mediator =
      [[SaveCardBottomSheetMediator alloc]
                initWithTabHelper:tab_helper
          autofillCommandsHandler:mock_autofill_commands_handler_];
  [first_mediator onBottomSheetDismissedWithLinkClicked:YES];
  [first_mediator disconnect];

  SaveCardBottomSheetMediator* second_mediator =
      [[SaveCardBottomSheetMediator alloc]
                initWithTabHelper:tab_helper
          autofillCommandsHandler:mock_autofill_commands_handler_];
  EXPECT_TRUE(second_mediator.hasSavedScanSaveAndFillEditState);

  FakeSaveCardBottomSheetConsumer* second_consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  second_mediator.consumer = second_consumer;
  EXPECT_FALSE(second_consumer.saveButtonEnabled);

  [second_mediator disconnect];
}

// Tests that tapping a legal link with only
// `kAutofillReshowSavePromptOnTabReturn` enabled does not save Scan and Save
// edit state.
TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill,
       LinkClickWithScanCardFlagDisabledDoesNotSaveScanSaveAndFillEditState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn},
                                {kAutofillReshowScanCardPromptOnTabReturn});
  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageScanSaveAndFillModelInTabHelper(tab_helper);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];
  [mediator didUpdateValue:base::SysUTF16ToNSString(kCardNumber)
                  forField:AutofillCreditCardUIType::kNumber];
  [mediator onBottomSheetDismissedWithLinkClicked:YES];
  [mediator disconnect];

  EXPECT_FALSE(model_ptr->scan_save_and_fill_edit_state().has_value());
  EXPECT_FALSE(model_ptr->scan_card_offer_result_pending());
}

// Tests that tapping a legal link with `kAutofillReshowSavePromptOnTabReturn`
// disabled does not save Scan and Save edit state.
TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill,
       LinkClickWithFlagDisabledDoesNotSaveScanSaveAndFillEditState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowScanCardPromptOnTabReturn},
                                {kAutofillReshowSavePromptOnTabReturn});

  [mediator_ didUpdateValue:base::SysUTF16ToNSString(kCardNumber)
                   forField:AutofillCreditCardUIType::kNumber];
  EXPECT_CALL(*model_, OnCanceled());
  [mediator_ onBottomSheetDismissedWithLinkClicked:YES];

  EXPECT_FALSE(model_->scan_save_and_fill_edit_state().has_value());
  EXPECT_FALSE(model_->scan_card_offer_result_pending());
}

// Tests that a Scan and Save prompt closed for a legal link logs
// `IOS.ScanCardOfferToSave` as `kIgnore` once when it expires without reshow.
TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill,
       LinkClickThenExpiryLogsScanCardOfferIgnoreOnce) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn,
                                 kAutofillReshowScanCardPromptOnTabReturn},
                                {});
  base::HistogramTester histogram_tester;
  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  StageScanSaveAndFillModelInTabHelper(tab_helper);

  SaveCardBottomSheetMediator* mediator = [[SaveCardBottomSheetMediator alloc]
            initWithTabHelper:tab_helper
      autofillCommandsHandler:mock_autofill_commands_handler_];
  [mediator onBottomSheetDismissedWithLinkClicked:YES];
  [mediator disconnect];
  histogram_tester.ExpectTotalCount(kScanCardOfferToSaveHistogram, 0);

  // Staging a new prompt expires the pending one.
  StageScanSaveAndFillModelInTabHelper(tab_helper);

  histogram_tester.ExpectUniqueSample(kScanCardOfferToSaveHistogram,
                                      ScanCardOfferToSaveAction::kIgnore, 1);
}

// Tests that a prompt reshown after a legal link click and then saved does not
// log `IOS.ScanCardOfferToSave` on expiry, since the reshown sheet logs it.
TEST_F(SaveCardBottomSheetMediatorTestForSaveScanAndFill,
       ReshowThenSaveDoesNotLogScanCardOfferOnExpiry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kAutofillReshowSavePromptOnTabReturn,
                                 kAutofillReshowScanCardPromptOnTabReturn},
                                {});
  base::HistogramTester histogram_tester;
  web::FakeWebState web_state;
  AutofillBottomSheetTabHelper* tab_helper =
      CreateTabHelperForWebState(&web_state);
  MockSaveCardBottomSheetModel* model_ptr =
      StageScanSaveAndFillModelInTabHelper(tab_helper);

  SaveCardBottomSheetMediator* first_mediator =
      [[SaveCardBottomSheetMediator alloc]
                initWithTabHelper:tab_helper
          autofillCommandsHandler:mock_autofill_commands_handler_];
  [first_mediator onBottomSheetDismissedWithLinkClicked:YES];
  [first_mediator disconnect];

  SaveCardBottomSheetMediator* second_mediator =
      [[SaveCardBottomSheetMediator alloc]
                initWithTabHelper:tab_helper
          autofillCommandsHandler:mock_autofill_commands_handler_];
  FakeSaveCardBottomSheetConsumer* second_consumer =
      [[FakeSaveCardBottomSheetConsumer alloc] init];
  second_mediator.consumer = second_consumer;
  EXPECT_CALL(*model_ptr, OnUpdatedAndAcceptedForSaveAndFill(testing::_));
  [second_mediator didTapSave];

  // Expires the prompt while the reshown sheet is still open.
  model_ptr->OnIgnored();
  [second_mediator disconnect];

  histogram_tester.ExpectTotalCount(kScanCardOfferToSaveHistogram, 0);
}
