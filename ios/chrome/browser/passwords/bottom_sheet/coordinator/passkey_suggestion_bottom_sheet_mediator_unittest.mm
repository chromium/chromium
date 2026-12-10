// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/passkey_suggestion_bottom_sheet_mediator.h"

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/password_manager/core/browser/passkey_credential.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/webauthn/core/browser/test_passkey_model.h"
#import "components/webauthn/ios/fake_ios_passkey_client.h"
#import "components/webauthn/ios/ios_passkey_client.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_java_script_feature.h"
#import "components/webauthn/ios/passkey_tab_helper.h"
#import "components/webauthn/ios/passkey_test_util.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/passkey_suggestion_bottom_sheet_exit_reason.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/password_suggestion_bottom_sheet_exit_reason.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/credential_suggestion_bottom_sheet_consumer.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

using password_manager::PasskeyCredential;

namespace {

constexpr char kFrameId[] = "11111111111111111111111111111111";
constexpr char kRemoteFrameId[] = "22222222222222222222222222222222";
constexpr char kRequestId[] = "request_id";
constexpr char kDisplayName[] = "display_name";

// Returns a generic PasskeyCredential.
PasskeyCredential CreatePasskeyCredential() {
  return PasskeyCredential(PasskeyCredential::Source::kGooglePasswordManager,
                           PasskeyCredential::RpId("example.com"),
                           PasskeyCredential::CredentialId({1, 2, 3, 4}),
                           PasskeyCredential::UserId(),
                           PasskeyCredential::Username("username"),
                           PasskeyCredential::DisplayName(kDisplayName));
}

}  // namespace

// Test fixture for PasskeySuggestionBottomSheetMediator.
class PasskeySuggestionBottomSheetMediatorTest : public PlatformTest {
 protected:
  PasskeySuggestionBottomSheetMediatorTest()
      : scoped_web_client_(std::make_unique<web::FakeWebClient>()) {
    web_state_list_ = std::make_unique<WebStateList>(&web_state_list_delegate_);
  }

  void SetUp() override {
    PlatformTest::SetUp();

    web::test::OverrideJavaScriptFeatures(
        &fake_browser_state_,
        {webauthn::PasskeyJavaScriptFeature::GetInstance()});

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state_ = web_state.get();
    web_state_->SetBrowserState(&fake_browser_state_);

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto frame = web::FakeWebFrame::Create(kFrameId, /*is_main_frame=*/true,
                                           GURL("https://example.com"));
    frame->set_browser_state(&fake_browser_state_);
    frames_manager->AddWebFrame(std::move(frame));

    auto other_frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto other_frame = web::FakeWebFrame::Create(
        kFrameId, /*is_main_frame=*/true, GURL("https://example.com"));
    other_frame->set_browser_state(&fake_browser_state_);
    other_frames_manager->AddWebFrame(std::move(other_frame));

    web::ContentWorld passkey_world =
        webauthn::PasskeyJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    web::ContentWorld other_world =
        passkey_world == web::ContentWorld::kPageContentWorld
            ? web::ContentWorld::kIsolatedWorld
            : web::ContentWorld::kPageContentWorld;

    web_state_->SetWebFramesManager(passkey_world, std::move(frames_manager));
    web_state_->SetWebFramesManager(other_world,
                                    std::move(other_frames_manager));
    webauthn::SetUpNavigationStateForWebState(web_state_,
                                              GURL("https://example.com"));

    web_state_list_->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());

    autofill::ChildFrameRegistrar* registrar =
        autofill::ChildFrameRegistrar::GetOrCreateForWebState(web_state_);
    autofill::LocalFrameToken local_token(
        *autofill::DeserializeJavaScriptFrameId(kFrameId));
    autofill::RemoteFrameToken remote_token(
        *autofill::DeserializeJavaScriptFrameId(kRemoteFrameId));
    registrar->RegisterMapping(remote_token, local_token);

    webauthn::IOSWebAuthnCredentialsDelegateFactory* factory =
        webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(web_state_);
    webauthn_credentials_delegate_ = factory->GetDelegateForFrameId(kFrameId);

    model_ = std::make_unique<webauthn::TestPasskeyModel>();
    auto client = std::make_unique<webauthn::FakeIOSPasskeyClient>();
    fake_client_ = client.get();
    webauthn::PasskeyTabHelper::CreateForWebState(web_state_, model_.get(),
                                                  /*password_store=*/nullptr,
                                                  std::move(client));

    consumer_ =
        OCMProtocolMock(@protocol(CredentialSuggestionBottomSheetConsumer));
    reauth_module_ = OCMProtocolMock(@protocol(ReauthenticationProtocol));
  }

  void TearDown() override { [mediator_ disconnect]; }

  void CreateMediator() {
    mediator_ = [[PasskeySuggestionBottomSheetMediator alloc]
        initWithWebStateList:web_state_list_.get()
                 requestInfo:{kFrameId, kRequestId,
                              autofill::RemoteFrameToken(
                                  *autofill::DeserializeJavaScriptFrameId(
                                      kRemoteFrameId))}
                reauthModule:reauth_module_];
  }

  web::WebTaskEnvironment task_environment_;
  web::ScopedTestingWebClient scoped_web_client_;
  std::unique_ptr<webauthn::TestPasskeyModel> model_;
  web::FakeBrowserState fake_browser_state_;
  FakeWebStateListDelegate web_state_list_delegate_;
  std::unique_ptr<WebStateList> web_state_list_;
  raw_ptr<web::FakeWebState> web_state_;
  raw_ptr<webauthn::IOSWebAuthnCredentialsDelegate>
      webauthn_credentials_delegate_;
  id consumer_;
  id reauth_module_;
  PasskeySuggestionBottomSheetMediator* mediator_;
  raw_ptr<webauthn::FakeIOSPasskeyClient> fake_client_;
};

// Tests that the consumer is notified with the available passkey suggestions.
TEST_F(PasskeySuggestionBottomSheetMediatorTest, InitializeSuggestions) {
  std::vector<PasskeyCredential> credentials = {CreatePasskeyCredential()};
  webauthn_credentials_delegate_->OnCredentialsReceived(
      credentials, kRequestId, /*is_conditional=*/false);

  CreateMediator();

  OCMExpect([consumer_
      setSuggestions:[OCMArg checkWithBlock:^BOOL(
                                 NSArray<FormSuggestion*>* suggestions) {
        EXPECT_EQ(suggestions.count, 1u);
        FormSuggestion* suggestion = suggestions[0];
        EXPECT_NSEQ(suggestion.value, base::SysUTF8ToNSString(kDisplayName));
        EXPECT_EQ(suggestion.type,
                  autofill::SuggestionType::kWebauthnCredential);
        return YES;
      }]
           andDomain:[OCMArg isNotNil]]);
  OCMExpect([consumer_
      setPrimaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_CONTINUE)
       secondaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_MORE_PASSKEYS)
        secondaryActionImage:[OCMArg any]]);

  [mediator_ setConsumer:consumer_];

  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that the consumer is not notified when there aren't any passkey
// suggestions to present.
TEST_F(PasskeySuggestionBottomSheetMediatorTest, HandleEmptySuggestions) {
  std::vector<PasskeyCredential> credentials;
  webauthn_credentials_delegate_->OnCredentialsReceived(
      credentials, kRequestId, /*is_conditional=*/false);

  CreateMediator();

  OCMReject([consumer_ setSuggestions:[OCMArg any] andDomain:[OCMArg any]]);

  [mediator_ setConsumer:consumer_];

  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that the mediator is correctly cleaned up when the WebStateList is
// destroyed. There are a lot of checked observer lists that could potentially
// cause a crash in the process, so this test ensures they're executed.
TEST_F(PasskeySuggestionBottomSheetMediatorTest,
       CleanupWhenWebStateListDestroyed) {
  CreateMediator();
  ASSERT_TRUE(mediator_);

  // Pointers in the test fixture must be nullified before the objects they
  // point to are destroyed to avoid dangling pointer errors.
  web_state_ = nullptr;
  webauthn_credentials_delegate_ = nullptr;
  fake_client_ = nullptr;

  web_state_list_.reset();
}

// Tests that onDismissWithoutAnyCredentialAction defers the request to the
// renderer.
TEST_F(PasskeySuggestionBottomSheetMediatorTest, DismissDefersToRenderer) {
  CreateMediator();
  ASSERT_TRUE(mediator_);

  webauthn::PasskeyTabHelper* helper =
      webauthn::PasskeyTabHelper::FromWebState(web_state_);

  // Create and handle an assertion request with matching ID and frame ID.
  webauthn::AssertionRequestParams params =
      webauthn::BuildAssertionRequestParams(
          {}, device::UserVerificationRequirement::kPreferred, kRequestId,
          kFrameId);
  helper->HandleGetRequestedEvent(std::move(params));

  // Dismiss the bottom sheet.
  [mediator_ onDismissWithoutAnyCredentialAction];

  // Verify that it was deferred to the renderer by checking JS execution on the
  // frame.
  web::WebFramesManager* frames_manager =
      webauthn::PasskeyJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state_);
  web::FakeWebFrame* main_frame =
      static_cast<web::FakeWebFrame*>(frames_manager->GetMainWebFrame());
  EXPECT_NE(main_frame->GetLastJavaScriptCall().find(u"deferToRenderer"),
            std::u16string::npos);
}

// Tests that passkey credentials are fetched and can be retrieved for a passkey
// suggestion.
TEST_F(PasskeySuggestionBottomSheetMediatorTest, FetchesPasskeyCredentials) {
  PasskeyCredential passkey = CreatePasskeyCredential();
  webauthn_credentials_delegate_->OnCredentialsReceived(
      {passkey}, kRequestId, /*is_conditional=*/false);

  CreateMediator();

  __block FormSuggestion* passkeySuggestion = nil;
  OCMExpect([consumer_
      setSuggestions:[OCMArg checkWithBlock:^BOOL(
                                 NSArray<FormSuggestion*>* suggestions) {
        EXPECT_EQ(suggestions.count, 1u);
        passkeySuggestion = suggestions[0];
        return YES;
      }]
           andDomain:[OCMArg isNotNil]]);
  OCMExpect([consumer_
      setPrimaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_CONTINUE)
       secondaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_MORE_PASSKEYS)
        secondaryActionImage:[OCMArg any]]);

  [mediator_ setConsumer:consumer_];
  EXPECT_OCMOCK_VERIFY(consumer_);
  ASSERT_TRUE(passkeySuggestion);

  std::optional<password_manager::CredentialUIEntry> credential =
      [mediator_ getCredentialForFormSuggestion:passkeySuggestion];
  ASSERT_TRUE(credential.has_value());
  EXPECT_EQ(credential.value(), password_manager::CredentialUIEntry(passkey));
}

// Tests that exit reasons map to
// `IOS.PasskeySuggestionBottomSheet.ExitReason` without emitting
// `IOS.PasswordBottomSheet.ExitReason`, and emit at most once per mediator
// instance.
TEST_F(PasskeySuggestionBottomSheetMediatorTest,
       LogExitReasonLogsPasskeySuggestionHistogramOnce) {
  struct TestCase {
    PasswordSuggestionBottomSheetExitReason input;
    PasskeySuggestionBottomSheetExitReason expected;
  };
  const TestCase test_cases[] = {
      {PasswordSuggestionBottomSheetExitReason::kDismissal,
       PasskeySuggestionBottomSheetExitReason::kDismissal},
      {PasswordSuggestionBottomSheetExitReason::kUsePasskeySuggestion,
       PasskeySuggestionBottomSheetExitReason::kUsePasskey},
      {PasswordSuggestionBottomSheetExitReason::kShowPasswordManager,
       PasskeySuggestionBottomSheetExitReason::kShowPasswordManager},
      {PasswordSuggestionBottomSheetExitReason::kShowPasswordDetails,
       PasskeySuggestionBottomSheetExitReason::kShowPasswordDetails},
      {PasswordSuggestionBottomSheetExitReason::kCouldNotPresent,
       PasskeySuggestionBottomSheetExitReason::kCouldNotPresent},
  };

  for (const TestCase& test_case : test_cases) {
    base::HistogramTester histogram_tester;
    CreateMediator();

    [mediator_ logExitReason:test_case.input];
    // Subsequent exit reason calls on the same instance must be ignored.
    [mediator_ logSecondaryAction];

    histogram_tester.ExpectUniqueSample(
        "IOS.PasskeySuggestionBottomSheet.ExitReason", test_case.expected, 1);
    histogram_tester.ExpectTotalCount("IOS.PasswordBottomSheet.ExitReason", 0);

    [mediator_ disconnect];
    mediator_ = nil;
  }
}

// Tests that `-logSecondaryAction` records `kMorePasskeys` on the modal passkey
// suggestion bottom sheet.
TEST_F(PasskeySuggestionBottomSheetMediatorTest,
       LogSecondaryActionLogsMorePasskeys) {
  base::HistogramTester histogram_tester;
  CreateMediator();

  [mediator_ logSecondaryAction];
  [mediator_ logExitReason:PasswordSuggestionBottomSheetExitReason::kDismissal];

  histogram_tester.ExpectUniqueSample(
      "IOS.PasskeySuggestionBottomSheet.ExitReason",
      PasskeySuggestionBottomSheetExitReason::kMorePasskeys, 1);
  histogram_tester.ExpectTotalCount("IOS.PasswordBottomSheet.ExitReason", 0);
}

// Tests that accepting a suggestion on the modal passkey sheet does not record
// password bottom sheet acceptance histograms or user actions.
TEST_F(PasskeySuggestionBottomSheetMediatorTest,
       LogSuggestionAcceptedDoesNotLogPasswordMetrics) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  CreateMediator();

  FormSuggestion* passkey_suggestion = [FormSuggestion
      suggestionWithValue:base::SysUTF8ToNSString(kDisplayName)
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Guid("cred_id")
           requiresReauth:YES];

  [mediator_ logSuggestionAccepted:passkey_suggestion atIndex:0];
  [mediator_ logDetailsValidCredential:YES];

  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "BottomSheet_Passkey_SuggestionAccepted"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "BottomSheet_Password_SuggestionAccepted"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "BottomSheet_Password_SuggestionAccepted_Backup"));
  histogram_tester.ExpectTotalCount(
      "Autofill.UserAcceptedSuggestionAtIndex.Passkey.BottomSheet", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.UserAcceptedSuggestionAtIndex.Password.BottomSheet", 0);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.TouchToFill.CredentialIndex", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.PasswordBottomSheet.Details.ValidCredential", 0);
}
