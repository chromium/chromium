// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_credentials_mediator.h"

#import <memory>
#import <string>
#import <string_view>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "components/affiliations/core/browser/fake_affiliation_service.h"
#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/form_activity_observer_bridge.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/fake_form_fetcher.h"
#import "components/password_manager/core/browser/passkey_credential.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "crypto/process_bound_string.h"
#import "ios/chrome/browser/affiliations/model/ios_chrome_affiliation_service_factory.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/form_fetcher_consumer_bridge.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_credentials_mediator+Testing.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/manual_fill/test/fake_manual_fill_content_injector.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_action_cell.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_password_cell.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_password_cell_mutator.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/password_consumer.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/password_list_navigator.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/password_counter_delegate_bridge.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/passwords/model/saved_passwords_presenter_observer.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

using password_manager::PasswordForm;
using password_manager::SavedPasswordsPresenter;
using password_manager::TestPasswordStore;
using url::Origin;

@interface ManualFillCredentialItem (Testing)
@property(nonatomic, strong, readonly) ManualFillCredential* credential;
@end

namespace {

constexpr char kExampleURL[] = "http://www.example.com/";
constexpr char kOtherExampleURL[] = "http://other.example.org/";
constexpr NSInteger kSampleCellIndex = 2;

constexpr char kSelectUsernameAction[] =
    "ManualFallback_Password_SelectUsername";
constexpr char kSelectPasswordAction[] =
    "ManualFallback_Password_SelectPassword";
constexpr char kSelectBackupPasswordAction[] =
    "ManualFallback_Password_SelectBackupPassword";
constexpr char kPasswordSuggestionAcceptedAction[] =
    "ManualFallback_Password_SuggestionAccepted";
constexpr char kBackupPasswordSuggestionAcceptedAction[] =
    "ManualFallback_Password_SuggestionAccepted_Backup";
constexpr char kAllPasswordsSuggestionAcceptedAction[] =
    "ManualFallback_AllPasswords_SuggestionAccepted";
constexpr char kBackupAllPasswordsSuggestionAcceptedAction[] =
    "ManualFallback_AllPasswords_SuggestionAccepted_Backup";

constexpr char kAcceptedSuggestionHistogram[] =
    "Autofill.UserAcceptedSuggestionAtIndex.Password.ManualFallback";
constexpr char kAcceptedSuggestionAllPasswordsHistogram[] =
    "Autofill.UserAcceptedSuggestionAtIndex.Password.ManualFallback."
    "AllPasswords";

NSString* const kTestUsername = @"test@gmail.com";
NSString* const kTestPassword = @"strongPa55w0rd";
NSString* const kTestBackupPassword = @"backupPa55w0rd";
NSString* const kTestSiteName = @"example.com";
NSString* const kTestHost = @"www.example.com";

// Creates a saved stored credential for `signon_realm`.
password_manager::StoredCredential CreateStoredCredential(
    std::string signon_realm = kExampleURL,
    std::u16string username = u"test@gmail.com",
    std::u16string password = u"strongPa55w0rd") {
  password_manager::StoredCredential cred;
  cred.username_value = std::move(username);
  cred.password_value = password_manager::PasswordString(std::move(password));
  cred.signon_realm = std::move(signon_realm);
  cred.in_store = PasswordForm::Store::kProfileStore;
  return cred;
}

// Returns an OCMock argument matcher verifying that a
// `ManualFillCredentialItem` array has `expected_count` items.
id CredentialItemsWithCount(NSUInteger expected_count) {
  return
      [OCMArg checkWithBlock:^BOOL(NSArray<ManualFillCredentialItem*>* items) {
        EXPECT_EQ(items.count, expected_count);
        return YES;
      }];
}

// Taps the username chip, password chip, and autofill form button for
// `credential` on `mediator`.
void TapAllCredentialActions(ManualFillCredentialsMediator* mediator,
                             ManualFillCredential* credential) {
  [mediator didTapUsernameChipForCredential:credential];
  [mediator didTapPasswordChipForCredential:credential];
  [mediator didTapAutofillFormButtonForCredential:credential
                                        cellIndex:kSampleCellIndex];
}

// Creates a `ManualFillCredential` for testing cell tap actions.
ManualFillCredential* CreateManualFillCredential(bool is_backup_credential) {
  return [[ManualFillCredential alloc]
        initWithUsername:kTestUsername
                password:is_backup_credential ? kTestBackupPassword
                                              : kTestPassword
             displayName:nil
                siteName:kTestSiteName
                    host:kTestHost
                     URL:GURL(kExampleURL)
      isBackupCredential:is_backup_credential];
}

}  // namespace

// Test fixture for testing the `ManualFillCredentialsMediator` class.
class ManualFillCredentialsMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    fake_web_state_ = std::make_unique<web::FakeWebState>();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(
            &password_manager::BuildPasswordStore<TestPasswordStore>));

    builder.AddTestingFactory(
        IOSChromeAffiliationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<affiliations::FakeAffiliationService>));

    profile_ = std::move(builder).Build();

    store_ =
        base::WrapRefCounted(static_cast<password_manager::TestPasswordStore*>(
            IOSChromeProfilePasswordStoreFactory::GetForProfile(
                profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
                .get()));

    affiliation_service_ = static_cast<affiliations::FakeAffiliationService*>(
        IOSChromeAffiliationServiceFactory::GetForProfile(profile_.get()));

    presenter_ = std::make_unique<SavedPasswordsPresenter>(
        affiliation_service_, store_, /*accont_store=*/nullptr);
    presenter_->Init();

    mediator_ = CreateMediator(Origin::Create(GURL(kExampleURL)),
                               /*show_autofill_form_button=*/true);

    consumer_ = OCMProtocolMock(@protocol(ManualFillPasswordConsumer));
    content_injector_ = [[FakeManualFillContentInjector alloc] init];
    content_injector_.activeOrigin = Origin::Create(GURL(kExampleURL));
    content_injector_.activeFrameID = web::kMainFakeFrameId;
    delegate_ =
        OCMStrictProtocolMock(@protocol(ManualFillCredentialsMediatorDelegate));
    mediator_.consumer = consumer_;
    mediator_.contentInjector = content_injector_;
    mediator_.delegate = delegate_;
  }

  void TearDown() override { [mediator_ disconnect]; }

  // Creates a `ManualFillCredentialsMediator` scoped to `origin` and `frame_id`
  // with `show_autofill_form_button` configured on the test `FakeWebState`.
  ManualFillCredentialsMediator* CreateMediator(
      const Origin& origin,
      bool show_autofill_form_button,
      std::string_view frame_id = web::kMainFakeFrameId) {
    return [[ManualFillCredentialsMediator alloc]
           initWithFaviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                     profile_.get())
                        webState:fake_web_state_.get()
                     syncService:SyncServiceFactory::GetForProfile(
                                     profile_.get())
                          origin:origin
                         frameID:std::string(frame_id)
        invokedOnObfuscatedField:NO
            profilePasswordStore:store_
            accountPasswordStore:nullptr
                    passkeyModel:nullptr
          showAutofillFormButton:show_autofill_form_button];
  }

  SavedPasswordsPresenter* presenter() { return presenter_.get(); }

  ManualFillCredentialsMediator* mediator() { return mediator_; }

  OCMockObject<ManualFillPasswordConsumer>* consumer() { return consumer_; }

  FakeManualFillContentInjector* content_injector() {
    return content_injector_;
  }

  OCMockObject<ManualFillCredentialsMediatorDelegate>* delegate() {
    return delegate_;
  }

  TestPasswordStore& GetTestStore() {
    return *static_cast<TestPasswordStore*>(
        IOSChromeProfilePasswordStoreFactory::GetForProfile(
            profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
            .get());
  }

  void WaitUntilPasswordIsSavedToStore() {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return GetAllLoginsSync(&GetTestStore()).size() == 1; }));
  }

  // Attaches `PasswordTabHelper` and a `FakeWebFramesManager` containing
  // `initial_frames` to `fake_web_state_` so `createFormFetcher` constructs a
  // real `FormFetcherImpl`.
  web::FakeWebFramesManager* AttachPasswordTabHelper(
      std::vector<std::unique_ptr<web::FakeWebFrame>> initial_frames = {}) {
    fake_web_state_->SetBrowserState(profile_.get());
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web::FakeWebFramesManager* frames_manager_ptr = frames_manager.get();
    for (auto& frame : initial_frames) {
      frame->set_browser_state(profile_.get());
      frames_manager->AddWebFrame(std::move(frame));
    }
    fake_web_state_->SetWebFramesManager(
        ContentWorldForAutofillJavascriptFeatures(), std::move(frames_manager));
    PasswordTabHelper::CreateForWebState(fake_web_state_.get());
    return frames_manager_ptr;
  }

  // Attaches a fake form fetcher populated with `credentials`, triggers
  // `fetchDidComplete`, and verifies that the consumer receives the expected
  // number of credentials.
  void CompleteFetchWithCredentials(
      const std::vector<PasswordForm>& credentials) {
    const NSUInteger expected_count = credentials.size();
    auto form_fetcher = std::make_unique<password_manager::FakeFormFetcher>();
    if (!credentials.empty()) {
      form_fetcher->SetBestMatches(credentials);
    }
    [mediator() setFormFetcher:std::move(form_fetcher)];

    ASSERT_TRUE([mediator() conformsToProtocol:@protocol(FormFetcherConsumer)]);
    id<FormFetcherConsumer> form_fetcher_consumer =
        static_cast<id<FormFetcherConsumer>>(mediator());

    OCMExpect([consumer()
        presentCredentials:CredentialItemsWithCount(expected_count)]);
    if (mediator().isActionSectionEnabled) {
      OCMExpect([consumer() presentActions:[OCMArg isNotNil]]);
    }
    [form_fetcher_consumer fetchDidComplete];
    EXPECT_OCMOCK_VERIFY(consumer());
  }

  // Dispatches a focus form activity event in `frame` to `target_mediator`.
  void SimulateFocusInFrame(ManualFillCredentialsMediator* target_mediator,
                            web::WebFrame* frame,
                            bool has_user_gesture) {
    ASSERT_TRUE(
        [target_mediator conformsToProtocol:@protocol(FormActivityObserver)]);
    id<FormActivityObserver> form_observer =
        static_cast<id<FormActivityObserver>>(target_mediator);

    autofill::FormActivityParams params;
    params.type = autofill::FormActivityParams::ActivityType::kFocus;
    params.has_user_gesture = has_user_gesture;
    [form_observer webState:fake_web_state_.get()
        didRegisterFormActivity:params
                        inFrame:frame];
  }

  // Dispatches a focus form activity event in `frame` to `mediator()`.
  void SimulateFocusInFrame(web::WebFrame* frame, bool has_user_gesture) {
    SimulateFocusInFrame(mediator(), frame, has_user_gesture);
  }

  // Expects password field injection for `credential` and triggers a password
  // chip tap.
  void ExpectAndTapPasswordChip(ManualFillCredential* credential,
                                NSString* expected_password,
                                bool expected_requires_same_frame = true) {
    const int expected_check_count = content_injector().canInjectCheckCount + 1;
    const int expected_pick_count = content_injector().didPickContentCount + 1;

    OCMExpect(
        [delegate() manualFillCredentialsMediatorWillInjectContent:mediator()]);

    [mediator() didTapPasswordChipForCredential:credential];

    EXPECT_OCMOCK_VERIFY(delegate());
    EXPECT_EQ(content_injector().canInjectCheckCount, expected_check_count);
    EXPECT_TRUE(content_injector().lastCanInjectPasswordField);
    EXPECT_TRUE(content_injector().lastCanInjectRequiresHTTPS);
    EXPECT_EQ(content_injector().didPickContentCount, expected_pick_count);
    EXPECT_NSEQ(content_injector().lastPickedContent, expected_password);
    EXPECT_TRUE(content_injector().lastPickedPasswordField);
    EXPECT_TRUE(content_injector().lastPickedRequiresHTTPS);
    EXPECT_TRUE(content_injector().lastPickedJumpToNextField);
    EXPECT_EQ(content_injector().lastPickedRequiresSameFrame,
              expected_requires_same_frame);
  }

  // Expects form autofill for `credential` with `expected_should_reauth` and
  // `expected_requires_same_frame`, and triggers an autofill form button tap
  // at `kSampleCellIndex`.
  void ExpectAndTapAutofillFormButton(ManualFillCredential* credential,
                                      bool expected_should_reauth,
                                      bool expected_requires_same_frame) {
    const int expected_autofill_count =
        content_injector().autofillFormCount + 1;

    OCMExpect(
        [delegate() manualFillCredentialsMediatorWillInjectContent:mediator()]);

    [mediator() didTapAutofillFormButtonForCredential:credential
                                            cellIndex:kSampleCellIndex];

    EXPECT_OCMOCK_VERIFY(delegate());
    EXPECT_EQ(content_injector().autofillFormCount, expected_autofill_count);
    EXPECT_EQ(content_injector().lastAutofillCredential, credential);
    EXPECT_EQ(content_injector().lastShouldReauth, expected_should_reauth);
    EXPECT_EQ(content_injector().lastAutofillRequiresSameFrame,
              expected_requires_same_frame);
  }

  // Returns the `IOSWebAuthnCredentialsDelegateFactory` attached to
  // `fake_web_state_`.
  webauthn::IOSWebAuthnCredentialsDelegateFactory*
  GetWebAuthnCredentialsDelegateFactory() {
    return webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(
        fake_web_state_.get());
  }

  // Fetches a single credential for `example.org` with `match_type`.
  ManualFillCredential* FetchCredential(
      affiliations::MatchType match_type,
      ManualFillCredentialsMediator* target_mediator = nil) {
    ManualFillCredentialsMediator* active_mediator =
        target_mediator ? target_mediator : mediator_;
    PasswordForm form;
    form.url = GURL("https://example.org/");
    form.signon_realm = "https://example.org/";
    form.password_value = password_manager::PasswordString(u"secret");
    form.match_type = match_type;

    auto fetcher = std::make_unique<password_manager::FakeFormFetcher>();
    fetcher->SetBestMatches({form});
    [active_mediator setFormFetcher:std::move(fetcher)];

    __block ManualFillCredential* credential = nil;
    OCMExpect([consumer()
        presentCredentials:[OCMArg
                               checkWithBlock:^(
                                   NSArray<ManualFillCredentialItem*>* items) {
                                 credential = items.firstObject.credential;
                                 return YES;
                               }]]);
    [static_cast<id<FormFetcherConsumer>>(active_mediator) fetchDidComplete];
    EXPECT_OCMOCK_VERIFY(consumer());
    return credential;
  }

 private:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::FakeWebState> fake_web_state_;
  scoped_refptr<TestPasswordStore> store_;
  std::unique_ptr<SavedPasswordsPresenter> presenter_;
  OCMockObject<ManualFillPasswordConsumer>* consumer_;
  FakeManualFillContentInjector* content_injector_;
  OCMockObject<ManualFillCredentialsMediatorDelegate>* delegate_;
  raw_ptr<affiliations::FakeAffiliationService> affiliation_service_ = nullptr;
  ManualFillCredentialsMediator* mediator_;
};

// Tests that the consumer is notified when the passwords related to the current
// site are fetched.
TEST_F(ManualFillCredentialsMediatorTest, NotifiesConsumerOnFetchDidComplete) {
  CompleteFetchWithCredentials({});
}

// Tests that the consumer is notified through `fetchAllPasswords` when the
// saved passwords change.
TEST_F(ManualFillCredentialsMediatorTest, NotifiesConsumerOnFetchAllPasswords) {
  // Set the mediator's saved passwords presenter.
  mediator().savedPasswordsPresenter = presenter();
  ASSERT_TRUE([mediator()
      conformsToProtocol:@protocol(SavedPasswordsPresenterObserver)]);
  id<SavedPasswordsPresenterObserver> saved_passwords_presenter_observer =
      static_cast<id<SavedPasswordsPresenterObserver>>(mediator());

  // Add password form to store so we get a result when getting the passwords
  // from the saved passwords presenter.
  password_manager::StoredCredential cred = CreateStoredCredential();
  GetTestStore().AddLogin(std::move(cred));
  WaitUntilPasswordIsSavedToStore();

  OCMExpect([consumer()
      presentCredentials:[OCMArg checkWithBlock:^(
                                     NSArray<ManualFillCredentialItem*>*
                                         credential_items) {
        EXPECT_EQ([credential_items count], 1u);
        return YES;
      }]]);

  // Call `savedPasswordsDidChange` to trigger a call to `fetchAllPasswords`.
  [saved_passwords_presenter_observer savedPasswordsDidChange];

  EXPECT_OCMOCK_VERIFY(consumer());
}

// Tests that the consumer is notified with the right credentials when a
// password form with a backup password is fetched.
TEST_F(ManualFillCredentialsMediatorTest,
       NotifiesConsumerWithBackupCredential) {
  // Set the mediator's saved passwords presenter.
  mediator().savedPasswordsPresenter = presenter();
  ASSERT_TRUE([mediator()
      conformsToProtocol:@protocol(SavedPasswordsPresenterObserver)]);
  id<SavedPasswordsPresenterObserver> saved_passwords_presenter_observer =
      static_cast<id<SavedPasswordsPresenterObserver>>(mediator());

  // Add a password form with a backup password to the store.
  password_manager::StoredCredential cred = CreateStoredCredential();
  cred.notes.emplace_back(
      password_manager::PasswordNote::kPasswordChangeBackupNoteName,
      u"backup password", base::Time::Now(), false);
  GetTestStore().AddLogin(std::move(cred));
  WaitUntilPasswordIsSavedToStore();

  auto check_credentials = ^(NSUInteger expected_count) {
    OCMExpect([consumer()
        presentCredentials:[OCMArg checkWithBlock:^BOOL(
                                       NSArray<ManualFillCredentialItem*>*
                                           credential_items) {
          EXPECT_EQ(credential_items.count, expected_count);
          return YES;
        }]]);

    // Call `savedPasswordsDidChange` to trigger a call to `fetchAllPasswords`.
    [saved_passwords_presenter_observer savedPasswordsDidChange];
  };

  check_credentials(2);

  EXPECT_OCMOCK_VERIFY(consumer());
}

// Tests that tapping the username chip injects the username, notifies the
// delegate, and logs `ManualFallback_Password_SelectUsername`.
TEST_F(ManualFillCredentialsMediatorTest, DidTapUsernameChipInjectsUsername) {
  base::UserActionTester user_action_tester;
  ManualFillCredential* credential =
      CreateManualFillCredential(/*is_backup_credential=*/false);

  OCMExpect(
      [delegate() manualFillCredentialsMediatorWillInjectContent:mediator()]);

  [mediator() didTapUsernameChipForCredential:credential];

  EXPECT_OCMOCK_VERIFY(delegate());
  EXPECT_EQ(content_injector().didPickContentCount, 1);
  EXPECT_NSEQ(content_injector().lastPickedContent, kTestUsername);
  EXPECT_FALSE(content_injector().lastPickedPasswordField);
  EXPECT_FALSE(content_injector().lastPickedRequiresHTTPS);
  EXPECT_TRUE(content_injector().lastPickedJumpToNextField);
  EXPECT_TRUE(content_injector().lastPickedRequiresSameFrame);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectUsernameAction), 1);

  // In site-scoped mode, username chip injection follows focus and passes
  // `requiresSameFrame:NO`.
  mediator().actionSectionEnabled = YES;
  CompleteFetchWithCredentials({});
  OCMExpect(
      [delegate() manualFillCredentialsMediatorWillInjectContent:mediator()]);
  [mediator() didTapUsernameChipForCredential:credential];
  EXPECT_OCMOCK_VERIFY(delegate());
  EXPECT_EQ(content_injector().didPickContentCount, 2);
  EXPECT_FALSE(content_injector().lastPickedRequiresSameFrame);
}

// Tests that tapping the password chip neither injects the password nor logs
// metrics when `canUserInjectInPasswordField:requiresHTTPS:` returns `NO`.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapPasswordChipRespectsInjectionCheck) {
  base::UserActionTester user_action_tester;
  ManualFillCredential* credential =
      CreateManualFillCredential(/*is_backup_credential=*/false);
  content_injector().canInjectResult = NO;

  [mediator() didTapPasswordChipForCredential:credential];

  EXPECT_OCMOCK_VERIFY(delegate());
  EXPECT_EQ(content_injector().canInjectCheckCount, 1);
  EXPECT_TRUE(content_injector().lastCanInjectPasswordField);
  EXPECT_TRUE(content_injector().lastCanInjectRequiresHTTPS);
  EXPECT_EQ(content_injector().didPickContentCount, 0);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectPasswordAction), 0);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectBackupPasswordAction), 0);
}

// Tests that tapping the password chip injects the password and logs the
// regular or backup user action when injection is allowed.
TEST_F(ManualFillCredentialsMediatorTest, DidTapPasswordChipInjectsPassword) {
  base::UserActionTester user_action_tester;

  ExpectAndTapPasswordChip(
      CreateManualFillCredential(/*is_backup_credential=*/false),
      kTestPassword);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectPasswordAction), 1);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectBackupPasswordAction), 0);

  ExpectAndTapPasswordChip(
      CreateManualFillCredential(/*is_backup_credential=*/true),
      kTestBackupPassword);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectBackupPasswordAction), 1);

  // In site-scoped mode, password chip injection follows focus and passes
  // `requiresSameFrame:NO`.
  mediator().actionSectionEnabled = YES;
  CompleteFetchWithCredentials({});
  ExpectAndTapPasswordChip(
      CreateManualFillCredential(/*is_backup_credential=*/false), kTestPassword,
      /*expected_requires_same_frame=*/false);
}

// Tests that tapping the autofill form button in regular manual fallback
// context requests reauthentication and logs regular and backup metrics.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapAutofillFormButtonInRegularContext) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  mediator().actionSectionEnabled = YES;
  CompleteFetchWithCredentials({});

  ExpectAndTapAutofillFormButton(
      CreateManualFillCredential(/*is_backup_credential=*/false),
      /*expected_should_reauth=*/true,
      /*expected_requires_same_frame=*/false);
  EXPECT_EQ(
      user_action_tester.GetActionCount(kPasswordSuggestionAcceptedAction), 1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                kBackupPasswordSuggestionAcceptedAction),
            0);

  ExpectAndTapAutofillFormButton(
      CreateManualFillCredential(/*is_backup_credential=*/true),
      /*expected_should_reauth=*/true,
      /*expected_requires_same_frame=*/false);
  EXPECT_EQ(user_action_tester.GetActionCount(
                kBackupPasswordSuggestionAcceptedAction),
            1);
  histogram_tester.ExpectUniqueSample(kAcceptedSuggestionHistogram,
                                      kSampleCellIndex, 2);
  histogram_tester.ExpectTotalCount(kAcceptedSuggestionAllPasswordsHistogram,
                                    0);
}

// Tests that tapping the autofill form button in the All Passwords context
// skips reauthentication and logs All Passwords regular and backup metrics.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapAutofillFormButtonInAllPasswordsContext) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  mediator().actionSectionEnabled = NO;

  ExpectAndTapAutofillFormButton(
      CreateManualFillCredential(/*is_backup_credential=*/false),
      /*expected_should_reauth=*/false,
      /*expected_requires_same_frame=*/true);
  EXPECT_EQ(
      user_action_tester.GetActionCount(kAllPasswordsSuggestionAcceptedAction),
      1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                kBackupAllPasswordsSuggestionAcceptedAction),
            0);

  ExpectAndTapAutofillFormButton(
      CreateManualFillCredential(/*is_backup_credential=*/true),
      /*expected_should_reauth=*/false,
      /*expected_requires_same_frame=*/true);
  EXPECT_EQ(user_action_tester.GetActionCount(
                kBackupAllPasswordsSuggestionAcceptedAction),
            1);
  histogram_tester.ExpectUniqueSample(kAcceptedSuggestionAllPasswordsHistogram,
                                      kSampleCellIndex, 2);
  histogram_tester.ExpectTotalCount(kAcceptedSuggestionHistogram, 0);
}

// Tests that tapping a grouped password chip confirms before injecting, and
// still injects after the mediator is torn down while the alert is presented.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapGroupedPasswordChipRequiresConfirmation) {
  base::UserActionTester user_action_tester;
  OCMockObject<PasswordListNavigator>* navigator =
      OCMStrictProtocolMock(@protocol(PasswordListNavigator));

  __block ProceduralBlock confirm = nil;
  __weak ManualFillCredentialsMediator* weak_mediator = nil;
  @autoreleasepool {
    ManualFillCredentialsMediator* local_mediator =
        CreateMediator(Origin::Create(GURL(kExampleURL)),
                       /*show_autofill_form_button=*/true);
    weak_mediator = local_mediator;
    local_mediator.consumer = consumer();
    local_mediator.contentInjector = content_injector();
    local_mediator.delegate = delegate();
    ManualFillCredential* credential =
        FetchCredential(affiliations::MatchType::kGrouped, local_mediator);
    local_mediator.navigator = navigator;
    local_mediator.actionSectionEnabled = YES;

    OCMExpect([navigator
        showGroupedPasswordConfirmationForOrigin:@"example.org"
                                      completion:[OCMArg checkWithBlock:^(
                                                             ProceduralBlock
                                                                 block) {
                                        confirm = block;
                                        return block != nil;
                                      }]]);
    [local_mediator didTapPasswordChipForCredential:credential];
    ASSERT_TRUE(confirm);
    EXPECT_EQ(content_injector().canInjectCheckCount, 1);
    EXPECT_TRUE(content_injector().lastCanInjectPasswordField);
    EXPECT_TRUE(content_injector().lastCanInjectRequiresHTTPS);
    EXPECT_EQ(content_injector().didPickContentCount, 0);
    EXPECT_EQ(user_action_tester.GetActionCount(kSelectPasswordAction), 0);

    // Simulate `FormInputAccessoryCoordinator` resetting expanded manual fill
    // before the user confirms the alert.
    [local_mediator disconnect];
  }
  ASSERT_EQ(weak_mediator, nil);

  confirm();

  EXPECT_EQ(content_injector().didPickContentCount, 1);
  EXPECT_NSEQ(content_injector().lastPickedContent, @"secret");
  EXPECT_TRUE(content_injector().lastPickedPasswordField);
  EXPECT_TRUE(content_injector().lastPickedRequiresHTTPS);
  EXPECT_TRUE(content_injector().lastPickedJumpToNextField);
  EXPECT_FALSE(content_injector().lastPickedRequiresSameFrame);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectPasswordAction), 1);
  EXPECT_OCMOCK_VERIFY(navigator);
}

// Tests that tapping the autofill form button for a grouped password confirms
// before autofilling, and still autofills after the mediator is torn down while
// the alert is presented.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapGroupedAutofillFormButtonRequiresConfirmation) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  OCMockObject<PasswordListNavigator>* navigator =
      OCMStrictProtocolMock(@protocol(PasswordListNavigator));

  ManualFillCredential* credential = nil;
  __block ProceduralBlock confirm = nil;
  __weak ManualFillCredentialsMediator* weak_mediator = nil;
  @autoreleasepool {
    ManualFillCredentialsMediator* local_mediator =
        CreateMediator(Origin::Create(GURL(kExampleURL)),
                       /*show_autofill_form_button=*/true);
    weak_mediator = local_mediator;
    local_mediator.consumer = consumer();
    local_mediator.contentInjector = content_injector();
    local_mediator.delegate = delegate();
    credential =
        FetchCredential(affiliations::MatchType::kGrouped, local_mediator);
    local_mediator.navigator = navigator;
    local_mediator.actionSectionEnabled = YES;

    OCMExpect([navigator
        showGroupedPasswordConfirmationForOrigin:@"example.org"
                                      completion:[OCMArg checkWithBlock:^(
                                                             ProceduralBlock
                                                                 block) {
                                        confirm = block;
                                        return block != nil;
                                      }]]);
    [local_mediator didTapAutofillFormButtonForCredential:credential
                                                cellIndex:0];
    ASSERT_TRUE(confirm);
    EXPECT_EQ(content_injector().canInjectCheckCount, 1);
    EXPECT_FALSE(content_injector().lastCanInjectPasswordField);
    EXPECT_TRUE(content_injector().lastCanInjectRequiresHTTPS);
    EXPECT_EQ(content_injector().autofillFormCount, 0);
    EXPECT_EQ(
        user_action_tester.GetActionCount(kPasswordSuggestionAcceptedAction),
        0);
    histogram_tester.ExpectTotalCount(kAcceptedSuggestionHistogram, 0);

    // Simulate `FormInputAccessoryCoordinator` resetting expanded manual fill
    // before the user confirms the alert.
    [local_mediator disconnect];
  }
  ASSERT_EQ(weak_mediator, nil);

  confirm();

  EXPECT_EQ(content_injector().autofillFormCount, 1);
  EXPECT_EQ(content_injector().lastAutofillCredential, credential);
  EXPECT_TRUE(content_injector().lastShouldReauth);
  EXPECT_FALSE(content_injector().lastAutofillRequiresSameFrame);
  EXPECT_EQ(
      user_action_tester.GetActionCount(kPasswordSuggestionAcceptedAction), 1);
  histogram_tester.ExpectUniqueSample(kAcceptedSuggestionHistogram, 0, 1);
  EXPECT_OCMOCK_VERIFY(navigator);
}

// Tests that grouped password confirmation aborts injection and metrics if the
// active frame origin or frame ID drifts before the user confirms.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapGroupedPasswordConfirmationAbortsOnFrameDrift) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  ManualFillCredential* credential =
      FetchCredential(affiliations::MatchType::kGrouped);
  OCMockObject<PasswordListNavigator>* navigator =
      OCMStrictProtocolMock(@protocol(PasswordListNavigator));
  mediator().navigator = navigator;
  mediator().actionSectionEnabled = YES;

  // Capture confirmation blocks for both chip tap and autofill form tap.
  __block ProceduralBlock confirm_chip = nil;
  OCMExpect([navigator
      showGroupedPasswordConfirmationForOrigin:@"example.org"
                                    completion:[OCMArg
                                                   checkWithBlock:^(
                                                       ProceduralBlock block) {
                                                     confirm_chip = block;
                                                     return block != nil;
                                                   }]]);
  [mediator() didTapPasswordChipForCredential:credential];
  ASSERT_TRUE(confirm_chip);

  __block ProceduralBlock confirm_autofill = nil;
  OCMExpect([navigator
      showGroupedPasswordConfirmationForOrigin:@"example.org"
                                    completion:[OCMArg
                                                   checkWithBlock:^(
                                                       ProceduralBlock block) {
                                                     confirm_autofill = block;
                                                     return block != nil;
                                                   }]]);
  [mediator() didTapAutofillFormButtonForCredential:credential cellIndex:0];
  ASSERT_TRUE(confirm_autofill);

  // Cross-origin drift must abort both completions.
  content_injector().activeOrigin =
      Origin::Create(GURL("https://other.example/"));
  confirm_chip();
  confirm_autofill();
  EXPECT_EQ(content_injector().didPickContentCount, 0);
  EXPECT_EQ(content_injector().autofillFormCount, 0);

  // Same-origin frame ID drift must also abort both completions.
  content_injector().activeOrigin = Origin::Create(GURL(kExampleURL));
  content_injector().activeFrameID = web::kChildFakeFrameId;
  confirm_chip();
  confirm_autofill();
  EXPECT_EQ(content_injector().didPickContentCount, 0);
  EXPECT_EQ(content_injector().autofillFormCount, 0);
  EXPECT_EQ(user_action_tester.GetActionCount(kSelectPasswordAction), 0);
  EXPECT_EQ(
      user_action_tester.GetActionCount(kPasswordSuggestionAcceptedAction), 0);
  histogram_tester.ExpectTotalCount(kAcceptedSuggestionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(navigator);
}

// Tests that tapping a grouped password chip injects directly when the
// confirmation feature is disabled.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapGroupedPasswordChipWithConfirmationDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kIOSManualFillGroupedPasswordConfirmation);
  ManualFillCredential* credential =
      FetchCredential(affiliations::MatchType::kGrouped);
  OCMockObject<PasswordListNavigator>* navigator =
      OCMStrictProtocolMock(@protocol(PasswordListNavigator));
  mediator().navigator = navigator;

  ExpectAndTapPasswordChip(credential, @"secret");
  EXPECT_OCMOCK_VERIFY(navigator);
}

// Tests that tapping a non-grouped fetched password injects without prompting.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapExactPasswordChipDoesNotPrompt) {
  ManualFillCredential* credential =
      FetchCredential(affiliations::MatchType::kExact);
  OCMockObject<PasswordListNavigator>* navigator =
      OCMStrictProtocolMock(@protocol(PasswordListNavigator));
  mediator().navigator = navigator;

  ExpectAndTapPasswordChip(credential, @"secret");
  EXPECT_OCMOCK_VERIFY(navigator);
}

// Tests that tapping the autofill form button for a grouped password does not
// prompt or log metrics when injection is disallowed.
TEST_F(ManualFillCredentialsMediatorTest,
       DidTapGroupedAutofillFormButtonBlockedWhenInjectionDisallowed) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  ManualFillCredential* credential =
      FetchCredential(affiliations::MatchType::kGrouped);
  OCMockObject<PasswordListNavigator>* navigator =
      OCMStrictProtocolMock(@protocol(PasswordListNavigator));
  mediator().navigator = navigator;

  content_injector().canInjectResult = NO;
  [mediator() didTapAutofillFormButtonForCredential:credential cellIndex:0];

  EXPECT_EQ(content_injector().canInjectCheckCount, 1);
  EXPECT_FALSE(content_injector().lastCanInjectPasswordField);
  EXPECT_TRUE(content_injector().lastCanInjectRequiresHTTPS);
  EXPECT_EQ(content_injector().autofillFormCount, 0);
  EXPECT_EQ(
      user_action_tester.GetActionCount(kPasswordSuggestionAcceptedAction), 0);
  histogram_tester.ExpectTotalCount(kAcceptedSuggestionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(navigator);
}

// Tests that initializing the mediator with an opaque origin presents an empty
// credential list, hides the "Select password..." action even when passwords
// are saved, and notifies the navigator.
TEST_F(ManualFillCredentialsMediatorTest,
       PresentsEmptyCredentialsWhenInitializedWithOpaqueOrigin) {
  ManualFillCredentialsMediator* opaque_mediator =
      CreateMediator(Origin(), /*show_autofill_form_button=*/false);
  opaque_mediator.actionSectionEnabled = YES;
  ASSERT_TRUE(
      [opaque_mediator conformsToProtocol:@protocol(PasswordCounterObserver)]);
  [static_cast<id<PasswordCounterObserver>>(opaque_mediator)
      passwordCounterChanged:1];

  OCMockObject<ManualFillPasswordConsumer>* mock_consumer =
      OCMProtocolMock(@protocol(ManualFillPasswordConsumer));
  OCMockObject<PasswordListNavigator>* mock_navigator =
      OCMProtocolMock(@protocol(PasswordListNavigator));
  opaque_mediator.consumer = mock_consumer;
  opaque_mediator.navigator = mock_navigator;

  OCMExpect([mock_consumer presentCredentials:CredentialItemsWithCount(0u)]);
  OCMExpect([mock_consumer
      presentActions:[OCMArg checkWithBlock:^BOOL(
                                 NSArray<ManualFillActionItem*>* action_items) {
        EXPECT_EQ(action_items.count, 2u);
        for (ManualFillActionItem* item in action_items) {
          EXPECT_NSNE(item.accessibilityIdentifier,
                      manual_fill::kOtherPasswordsAccessibilityIdentifier);
        }
        return YES;
      }]]);
  OCMExpect([mock_navigator passwordsFetched]);

  [opaque_mediator fetchPasswordsForOrigin];

  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_OCMOCK_VERIFY(mock_navigator);
  [opaque_mediator disconnect];
}

// Tests that focusing a field in a different origin frame immediately clears
// displayed credentials without logging a spurious empty presentation, starts a
// new fetch for the cross-origin frame, and presents the new origin's
// credentials once fetched, while non-user-gesture events are ignored.
TEST_F(ManualFillCredentialsMediatorTest,
       ClearsCredentialsOnCrossOriginFrameFocus) {
  AttachPasswordTabHelper();

  // Store a credential for the cross-origin frame so the production
  // `FormFetcherImpl` refetch produces a distinct result.
  GetTestStore().AddLogin(CreateStoredCredential(
      kOtherExampleURL, u"other@example.org", u"otherPa55w0rd"));
  WaitUntilPasswordIsSavedToStore();

  mediator().actionSectionEnabled = YES;
  CompleteFetchWithCredentials(
      {password_manager::ToPasswordForm(CreateStoredCredential())});

  auto cross_origin_frame = web::FakeWebFrame::CreateChildWebFrame(
      Origin::Create(GURL(kOtherExampleURL)));

  // Replace the consumer with a strict mock before the non-user-gesture focus
  // so any unexpected consumer call during the ignored focus fails immediately.
  OCMockObject<ManualFillPasswordConsumer>* strict_consumer =
      OCMStrictProtocolMock(@protocol(ManualFillPasswordConsumer));
  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(1u)]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  mediator().consumer = strict_consumer;
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Non-user-gesture focus events must be ignored.
  SimulateFocusInFrame(cross_origin_frame.get(), /*has_user_gesture=*/false);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Synchronously clear stale UI and update actions while the refetch is in
  // flight, then present the fetched cross-origin credentials asynchronously.
  OCMExpect([strict_consumer clearCredentials]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);

  SimulateFocusInFrame(cross_origin_frame.get(), /*has_user_gesture=*/true);

  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // While the cross-origin refetch is in flight, credential injection must be
  // blocked even if the active origin and frame ID already match the new frame.
  content_injector().activeOrigin = Origin::Create(GURL(kOtherExampleURL));
  content_injector().activeFrameID = cross_origin_frame->GetFrameId();
  [mediator()
      didTapUsernameChipForCredential:CreateManualFillCredential(
                                          /*is_backup_credential=*/false)];
  EXPECT_EQ(content_injector().didPickContentCount, 0);

  // Once the async `FormFetcherImpl` completes, the cross-origin credential is
  // presented.
  auto refetched_credentials_presented = std::make_shared<bool>(false);
  OCMExpect([strict_consumer
      presentCredentials:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<ManualFillCredentialItem*>*
                                         credential_items) {
        EXPECT_EQ(credential_items.count, 1u);
        if (credential_items.count == 1u) {
          EXPECT_NSEQ(credential_items[0].username, @"other@example.org");
        }
        *refetched_credentials_presented = true;
        return YES;
      }]]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return *refetched_credentials_presented; }));
  EXPECT_OCMOCK_VERIFY(strict_consumer);
}

// Tests that credential injection is blocked when the active web frame origin
// does not match the mediator's origin in the site-scoped context, while
// same-origin injections (including affiliated credentials) are allowed.
TEST_F(ManualFillCredentialsMediatorTest,
       VerifiesActiveFrameOriginBeforeContentInjection) {
  mediator().actionSectionEnabled = YES;
  CompleteFetchWithCredentials({});

  ManualFillCredential* affiliated_credential = [[ManualFillCredential alloc]
        initWithUsername:kTestUsername
                password:kTestPassword
             displayName:nil
                siteName:@"example.co.uk"
                    host:@"example.co.uk"
                     URL:GURL("http://www.example.co.uk/")
      isBackupCredential:NO];

  // Cross-origin active frame, opaque active frame, same-origin frame ID
  // mismatch (e.g., after a same-origin reload), and nil injector must all
  // reject injection without notifying the delegate or calling the injector.
  content_injector().activeOrigin = Origin::Create(GURL(kOtherExampleURL));
  content_injector().activeFrameID = web::kMainFakeFrameId;
  TapAllCredentialActions(mediator(), affiliated_credential);

  content_injector().activeOrigin = Origin();
  TapAllCredentialActions(mediator(), affiliated_credential);

  content_injector().activeOrigin = Origin::Create(GURL(kExampleURL));
  content_injector().activeFrameID = web::kChildFakeFrameId;
  TapAllCredentialActions(mediator(), affiliated_credential);

  mediator().contentInjector = nil;
  [mediator() didTapUsernameChipForCredential:affiliated_credential];
  mediator().contentInjector = content_injector();

  EXPECT_OCMOCK_VERIFY(delegate());
  EXPECT_EQ(content_injector().didPickContentCount, 0);
  EXPECT_EQ(content_injector().autofillFormCount, 0);

  // User-gesture focus on a same-origin child frame updates the pinned frame ID
  // without clearing or refetching credentials, permitting injection into that
  // frame (including affiliated credentials).
  OCMockObject<ManualFillPasswordConsumer>* strict_consumer =
      OCMStrictProtocolMock(@protocol(ManualFillPasswordConsumer));
  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(0u)]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  mediator().consumer = strict_consumer;
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  auto same_origin_child =
      web::FakeWebFrame::CreateChildWebFrame(Origin::Create(GURL(kExampleURL)));
  SimulateFocusInFrame(same_origin_child.get(), /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);
  mediator().consumer = consumer();

  content_injector().activeOrigin = Origin::Create(GURL(kExampleURL));
  content_injector().activeFrameID = web::kChildFakeFrameId;
  OCMExpect(
      [delegate() manualFillCredentialsMediatorWillInjectContent:mediator()]);
  [mediator() didTapUsernameChipForCredential:affiliated_credential];
  EXPECT_OCMOCK_VERIFY(delegate());
  EXPECT_EQ(content_injector().didPickContentCount, 1);

  ExpectAndTapPasswordChip(affiliated_credential, kTestPassword,
                           /*expected_requires_same_frame=*/false);
  ExpectAndTapAutofillFormButton(affiliated_credential,
                                 /*expected_should_reauth=*/true,
                                 /*expected_requires_same_frame=*/false);

  // Refocus the main frame so the All Passwords checks below start pinned to
  // `web::kMainFakeFrameId`.
  auto main_frame =
      web::FakeWebFrame::CreateMainWebFrame(Origin::Create(GURL(kExampleURL)));
  SimulateFocusInFrame(main_frame.get(), /*has_user_gesture=*/true);

  // In the All Passwords context (`actionSectionEnabled` = `NO`), injection is
  // pinned to both the confirmed origin and confirmed frame ID: rejected taps
  // must dismiss the stale sheet via the delegate without injecting content.
  mediator().actionSectionEnabled = NO;
  auto expect_dismiss_on_all_actions = [&] {
    for (int i = 0; i < 3; ++i) {
      OCMExpect([delegate()
          manualFillCredentialsMediatorWantsToBeDismissed:mediator()]);
    }
    TapAllCredentialActions(mediator(), affiliated_credential);
  };

  // Same-origin frame switch must be rejected and dismiss the sheet.
  content_injector().activeOrigin = Origin::Create(GURL(kExampleURL));
  content_injector().activeFrameID = web::kChildFakeFrameId;
  expect_dismiss_on_all_actions();

  // Cross-origin frame with the same frame ID must be rejected.
  content_injector().activeOrigin = Origin::Create(GURL(kOtherExampleURL));
  content_injector().activeFrameID = web::kMainFakeFrameId;
  expect_dismiss_on_all_actions();

  // Opaque active origin must be rejected.
  content_injector().activeOrigin = Origin();
  expect_dismiss_on_all_actions();

  // Matching empty `frameID` and `activeFrameID` must fail closed.
  ManualFillCredentialsMediator* empty_frame_mediator =
      CreateMediator(Origin::Create(GURL(kExampleURL)),
                     /*show_autofill_form_button=*/true, /*frame_id=*/"");
  OCMockObject<ManualFillCredentialsMediatorDelegate>* empty_frame_delegate =
      OCMStrictProtocolMock(@protocol(ManualFillCredentialsMediatorDelegate));
  empty_frame_mediator.actionSectionEnabled = NO;
  empty_frame_mediator.contentInjector = content_injector();
  empty_frame_mediator.delegate = empty_frame_delegate;
  content_injector().activeOrigin = Origin::Create(GURL(kExampleURL));
  content_injector().activeFrameID = std::string();
  OCMExpect([empty_frame_delegate
      manualFillCredentialsMediatorWantsToBeDismissed:empty_frame_mediator]);
  [empty_frame_mediator didTapUsernameChipForCredential:affiliated_credential];
  EXPECT_OCMOCK_VERIFY(empty_frame_delegate);
  [empty_frame_mediator disconnect];

  // Matching opaque origin (same nonce) on both mediator and active frame must
  // still fail closed.
  const Origin shared_opaque_origin;
  ManualFillCredentialsMediator* opaque_mediator =
      CreateMediator(shared_opaque_origin, /*show_autofill_form_button=*/true);
  OCMockObject<ManualFillCredentialsMediatorDelegate>* opaque_delegate =
      OCMStrictProtocolMock(@protocol(ManualFillCredentialsMediatorDelegate));
  opaque_mediator.actionSectionEnabled = NO;
  opaque_mediator.contentInjector = content_injector();
  opaque_mediator.delegate = opaque_delegate;
  content_injector().activeOrigin = shared_opaque_origin;
  content_injector().activeFrameID = web::kMainFakeFrameId;
  OCMExpect([opaque_delegate
      manualFillCredentialsMediatorWantsToBeDismissed:opaque_mediator]);
  [opaque_mediator didTapUsernameChipForCredential:affiliated_credential];
  EXPECT_OCMOCK_VERIFY(opaque_delegate);
  [opaque_mediator disconnect];

  EXPECT_OCMOCK_VERIFY(delegate());
  EXPECT_EQ(content_injector().didPickContentCount, 2);
  EXPECT_EQ(content_injector().autofillFormCount, 1);

  // Matching both the confirmed origin and frame ID allows All Passwords
  // injection without reauthentication.
  content_injector().activeOrigin = Origin::Create(GURL(kExampleURL));
  content_injector().activeFrameID = web::kMainFakeFrameId;
  ExpectAndTapAutofillFormButton(affiliated_credential,
                                 /*expected_should_reauth=*/false,
                                 /*expected_requires_same_frame=*/true);
}

// Tests that `file://host/` origins preserve their host without round-tripping
// through `Origin::GetURL()`, permitting confirmed fills and avoiding spurious
// cross-origin refetches on same-origin focus events.
TEST_F(ManualFillCredentialsMediatorTest,
       PreservesFileHostOriginForInjectionAndFocus) {
  const Origin file_host_origin =
      Origin::Create(GURL("file://fileserver/login.html"));
  ASSERT_FALSE(file_host_origin.opaque());
  ASSERT_EQ(file_host_origin.host(), "fileserver");

  ManualFillCredentialsMediator* file_mediator =
      CreateMediator(file_host_origin, /*show_autofill_form_button=*/true);
  OCMockObject<ManualFillPasswordConsumer>* strict_consumer =
      OCMStrictProtocolMock(@protocol(ManualFillPasswordConsumer));
  OCMockObject<ManualFillCredentialsMediatorDelegate>* strict_delegate =
      OCMStrictProtocolMock(@protocol(ManualFillCredentialsMediatorDelegate));
  file_mediator.actionSectionEnabled = NO;
  file_mediator.consumer = strict_consumer;
  file_mediator.contentInjector = content_injector();
  file_mediator.delegate = strict_delegate;

  ManualFillCredential* credential =
      CreateManualFillCredential(/*is_backup_credential=*/false);

  // Same `file://fileserver/` origin must be permitted.
  content_injector().activeOrigin = file_host_origin;
  OCMExpect([strict_delegate
      manualFillCredentialsMediatorWillInjectContent:file_mediator]);
  [file_mediator didTapUsernameChipForCredential:credential];
  EXPECT_OCMOCK_VERIFY(strict_delegate);
  EXPECT_EQ(content_injector().didPickContentCount, 1);

  // A `file:///` origin with an empty host is distinct and must be rejected and
  // dismiss the All Passwords sheet.
  content_injector().activeOrigin = Origin::Create(GURL("file:///"));
  OCMExpect([strict_delegate
      manualFillCredentialsMediatorWantsToBeDismissed:file_mediator]);
  [file_mediator didTapUsernameChipForCredential:credential];
  EXPECT_OCMOCK_VERIFY(strict_delegate);
  EXPECT_EQ(content_injector().didPickContentCount, 1);

  // In site-scoped context, focusing the same `file://fileserver/` origin must
  // not trigger an origin-change clear/refetch.
  file_mediator.actionSectionEnabled = YES;
  auto same_origin_frame =
      web::FakeWebFrame::CreateMainWebFrame(file_host_origin);
  SimulateFocusInFrame(file_mediator, same_origin_frame.get(),
                       /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  [file_mediator disconnect];
}

// Tests that cross-origin focus does not mutate the confirmed origin in the All
// Passwords context, and that focusing an opaque frame in site-scoped mode
// synchronously clears displayed credentials.
TEST_F(ManualFillCredentialsMediatorTest,
       AllPasswordsKeepsOriginOnFocusAndSiteScopedClearsOnOpaqueFocus) {
  ManualFillCredential* credential =
      CreateManualFillCredential(/*is_backup_credential=*/false);
  auto cross_origin_frame = web::FakeWebFrame::CreateChildWebFrame(
      Origin::Create(GURL(kOtherExampleURL)));

  // In All Passwords mode, a user-gesture cross-origin focus must not update
  // the mediator's confirmed origin or clear the list.
  mediator().actionSectionEnabled = NO;
  OCMockObject<ManualFillPasswordConsumer>* strict_consumer =
      OCMStrictProtocolMock(@protocol(ManualFillPasswordConsumer));
  mediator().consumer = strict_consumer;
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  SimulateFocusInFrame(cross_origin_frame.get(), /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Because the confirmed origin remains `kExampleURL`, a tap while active
  // origin is `kOtherExampleURL` must still fail closed and dismiss.
  content_injector().activeOrigin = Origin::Create(GURL(kOtherExampleURL));
  content_injector().activeFrameID = web::kMainFakeFrameId;
  OCMExpect(
      [delegate() manualFillCredentialsMediatorWantsToBeDismissed:mediator()]);
  [mediator() didTapUsernameChipForCredential:credential];
  EXPECT_OCMOCK_VERIFY(delegate());
  EXPECT_EQ(content_injector().didPickContentCount, 0);

  // In site-scoped mode, focusing an opaque frame synchronously clears
  // credentials via `presentCredentials:@[]` and blocks injection.
  mediator().actionSectionEnabled = YES;
  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(0u)]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  auto opaque_frame = web::FakeWebFrame::CreateChildWebFrame(Origin());
  SimulateFocusInFrame(opaque_frame.get(), /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  content_injector().activeOrigin = opaque_frame->GetSecurityOrigin();
  [mediator() didTapUsernameChipForCredential:credential];
  EXPECT_EQ(content_injector().didPickContentCount, 0);
}

// Tests that passkeys are scoped to the target frame: the initial lookup uses
// the focused frame's ID, same-origin focus retargets passkeys without
// refetching passwords, cross-origin focus refetches, and opaque focus clears.
TEST_F(ManualFillCredentialsMediatorTest, ScopesPasskeysToActiveFrameOrigin) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kIOSPasskeyShim, kIOSPasskeyConditionalLoginWithShim}, {});

  constexpr char kSameOriginChildFrameID[] = "same-origin-child-frame";
  constexpr char kSameOriginPendingFrameID[] = "same-origin-pending-frame";
  auto main_frame =
      web::FakeWebFrame::CreateMainWebFrame(Origin::Create(GURL(kExampleURL)));
  auto same_origin_child_frame = web::FakeWebFrame::Create(
      kSameOriginChildFrameID, /*is_main_frame=*/false,
      Origin::Create(GURL(kExampleURL)));
  web::FakeWebFrame* same_origin_child_ptr = same_origin_child_frame.get();
  auto same_origin_pending_frame = web::FakeWebFrame::Create(
      kSameOriginPendingFrameID, /*is_main_frame=*/false,
      Origin::Create(GURL(kExampleURL)));
  web::FakeWebFrame* same_origin_pending_ptr = same_origin_pending_frame.get();
  auto cross_origin_frame = web::FakeWebFrame::CreateChildWebFrame(
      Origin::Create(GURL(kOtherExampleURL)));
  web::FakeWebFrame* cross_origin_frame_ptr = cross_origin_frame.get();
  std::vector<std::unique_ptr<web::FakeWebFrame>> initial_frames;
  initial_frames.push_back(std::move(main_frame));
  initial_frames.push_back(std::move(same_origin_child_frame));
  initial_frames.push_back(std::move(same_origin_pending_frame));
  initial_frames.push_back(std::move(cross_origin_frame));
  AttachPasswordTabHelper(std::move(initial_frames));

  webauthn::IOSWebAuthnCredentialsDelegateFactory* factory =
      GetWebAuthnCredentialsDelegateFactory();
  ASSERT_TRUE(factory);

  // Populate passkeys on both a same-origin child frame and a cross-origin
  // child frame, leaving the focused main frame and `same_origin_pending_frame`
  // without passkeys initially.
  password_manager::PasskeyCredential same_origin_child_passkey(
      password_manager::PasskeyCredential::Source::kGooglePasswordManager,
      password_manager::PasskeyCredential::RpId("www.example.com"),
      password_manager::PasskeyCredential::CredentialId({7, 8, 9}),
      password_manager::PasskeyCredential::UserId({1, 1, 1}),
      password_manager::PasskeyCredential::Username("child-passkey@example"),
      password_manager::PasskeyCredential::DisplayName("Child User"));
  factory->GetDelegateForFrameId(kSameOriginChildFrameID)
      ->OnCredentialsReceived({same_origin_child_passkey}, "req-child",
                              /*is_conditional=*/true);

  password_manager::PasskeyCredential other_passkey(
      password_manager::PasskeyCredential::Source::kGooglePasswordManager,
      password_manager::PasskeyCredential::RpId("other.example.org"),
      password_manager::PasskeyCredential::CredentialId({1, 2, 3}),
      password_manager::PasskeyCredential::UserId({4, 5, 6}),
      password_manager::PasskeyCredential::Username("other-passkey@org"),
      password_manager::PasskeyCredential::DisplayName("Other User"));
  factory->GetDelegateForFrameId(web::kChildFakeFrameId)
      ->OnCredentialsReceived({other_passkey}, "req-other",
                              /*is_conditional=*/true);

  mediator().actionSectionEnabled = YES;
  OCMockObject<ManualFillPasswordConsumer>* strict_consumer =
      OCMStrictProtocolMock(@protocol(ManualFillPasswordConsumer));
  mediator().consumer = strict_consumer;
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Initial fetch for `web::kMainFakeFrameId` looks up `_webAuthnDelegate` by
  // frame ID directly, so it must skip both the cross-origin frame's and the
  // unfocused same-origin child frame's passkeys.
  auto initial_fetch_done = std::make_shared<bool>(false);
  OCMExpect([strict_consumer
      presentCredentials:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<ManualFillCredentialItem*>*
                                         credential_items) {
        EXPECT_EQ(credential_items.count, 0u);
        *initial_fetch_done = true;
        return YES;
      }]]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  [mediator() fetchPasswordsForOrigin];
  ASSERT_TRUE(base::test::RunUntil([&]() { return *initial_fetch_done; }));
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Focusing another same-origin frame when neither frame has passkeys does not
  // re-post to the consumer.
  SimulateFocusInFrame(same_origin_pending_ptr, /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Focusing the same-origin child frame that already has passkeys immediately
  // refreshes the consumer with that frame's passkey without refetching
  // passwords.
  OCMExpect([strict_consumer
      presentCredentials:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<ManualFillCredentialItem*>*
                                         credential_items) {
        EXPECT_EQ(credential_items.count, 1u);
        if (credential_items.count == 1u) {
          EXPECT_NSEQ(credential_items[0].username, @"child-passkey@example");
          EXPECT_EQ(credential_items[0].credentialType,
                    ManualFillCredentialType::kPasskey);
        }
        return YES;
      }]]);
  SimulateFocusInFrame(same_origin_child_ptr, /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Switching back to the same-origin frame whose passkeys are still pending
  // immediately clears the prior frame's passkeys and subscribes so newly
  // arriving passkeys surface automatically.
  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(0u)]);
  SimulateFocusInFrame(same_origin_pending_ptr, /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  password_manager::PasskeyCredential pending_frame_passkey(
      password_manager::PasskeyCredential::Source::kGooglePasswordManager,
      password_manager::PasskeyCredential::RpId("www.example.com"),
      password_manager::PasskeyCredential::CredentialId({4, 5, 6}),
      password_manager::PasskeyCredential::UserId({2, 2, 2}),
      password_manager::PasskeyCredential::Username("pending-passkey@example"),
      password_manager::PasskeyCredential::DisplayName("Pending User"));
  OCMExpect([strict_consumer
      presentCredentials:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<ManualFillCredentialItem*>*
                                         credential_items) {
        EXPECT_EQ(credential_items.count, 1u);
        if (credential_items.count == 1u) {
          EXPECT_NSEQ(credential_items[0].username, @"pending-passkey@example");
          EXPECT_EQ(credential_items[0].credentialType,
                    ManualFillCredentialType::kPasskey);
        }
        return YES;
      }]]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  factory->GetDelegateForFrameId(kSameOriginPendingFrameID)
      ->OnCredentialsReceived({pending_frame_passkey}, "req-pending",
                              /*is_conditional=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Focusing the cross-origin frame switches `_webAuthnDelegate` and presents
  // the cross-origin passkey once the refetch completes.
  OCMExpect([strict_consumer clearCredentials]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  auto cross_origin_passkey_presented = std::make_shared<bool>(false);
  OCMExpect([strict_consumer
      presentCredentials:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<ManualFillCredentialItem*>*
                                         credential_items) {
        EXPECT_EQ(credential_items.count, 1u);
        if (credential_items.count == 1u) {
          EXPECT_NSEQ(credential_items[0].username, @"other-passkey@org");
          EXPECT_EQ(credential_items[0].credentialType,
                    ManualFillCredentialType::kPasskey);
        }
        *cross_origin_passkey_presented = true;
        return YES;
      }]]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  SimulateFocusInFrame(cross_origin_frame_ptr, /*has_user_gesture=*/true);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return *cross_origin_passkey_presented; }));
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Focusing an opaque frame clears `_webAuthnDelegate` and presents 0 items.
  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(0u)]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  auto opaque_frame = web::FakeWebFrame::CreateChildWebFrame(Origin());
  SimulateFocusInFrame(opaque_frame.get(), /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);
}

// Tests that focusing a same-origin frame without passkeys clears previously
// presented passkeys even when the prior frame's WebAuthn delegate was cleared
// or destroyed (e.g., frame unloaded) before the focus change.
TEST_F(ManualFillCredentialsMediatorTest,
       ClearsStalePasskeysWhenPriorSameOriginFrameUnloadsOrClears) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kIOSPasskeyShim, kIOSPasskeyConditionalLoginWithShim}, {});

  constexpr char kClearedFrameID[] = "same-origin-cleared-frame";
  constexpr char kUnloadedFrameID[] = "same-origin-unloaded-frame";
  constexpr char kTargetFrameID[] = "same-origin-target-frame";

  const Origin example_origin = Origin::Create(GURL(kExampleURL));
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(example_origin);
  auto cleared_frame = web::FakeWebFrame::Create(
      kClearedFrameID, /*is_main_frame=*/false, example_origin);
  web::FakeWebFrame* cleared_frame_ptr = cleared_frame.get();
  auto unloaded_frame = web::FakeWebFrame::Create(
      kUnloadedFrameID, /*is_main_frame=*/false, example_origin);
  web::FakeWebFrame* unloaded_frame_ptr = unloaded_frame.get();
  auto target_frame = web::FakeWebFrame::Create(
      kTargetFrameID, /*is_main_frame=*/false, example_origin);
  web::FakeWebFrame* target_frame_ptr = target_frame.get();

  std::vector<std::unique_ptr<web::FakeWebFrame>> initial_frames;
  initial_frames.push_back(std::move(main_frame));
  initial_frames.push_back(std::move(cleared_frame));
  initial_frames.push_back(std::move(unloaded_frame));
  initial_frames.push_back(std::move(target_frame));
  web::FakeWebFramesManager* frames_manager =
      AttachPasswordTabHelper(std::move(initial_frames));

  webauthn::IOSWebAuthnCredentialsDelegateFactory* factory =
      GetWebAuthnCredentialsDelegateFactory();
  ASSERT_TRUE(factory);

  password_manager::PasskeyCredential passkey(
      password_manager::PasskeyCredential::Source::kGooglePasswordManager,
      password_manager::PasskeyCredential::RpId("www.example.com"),
      password_manager::PasskeyCredential::CredentialId({7, 8, 9}),
      password_manager::PasskeyCredential::UserId({1, 1, 1}),
      password_manager::PasskeyCredential::Username("passkey@example"),
      password_manager::PasskeyCredential::DisplayName("Passkey User"));
  factory->GetDelegateForFrameId(kClearedFrameID)
      ->OnCredentialsReceived({passkey}, "req-cleared",
                              /*is_conditional=*/true);
  factory->GetDelegateForFrameId(kUnloadedFrameID)
      ->OnCredentialsReceived({passkey}, "req-unloaded",
                              /*is_conditional=*/true);

  mediator().actionSectionEnabled = YES;
  OCMockObject<ManualFillPasswordConsumer>* strict_consumer =
      OCMStrictProtocolMock(@protocol(ManualFillPasswordConsumer));
  mediator().consumer = strict_consumer;
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  auto initial_fetch_done = std::make_shared<bool>(false);
  OCMExpect([strict_consumer
      presentCredentials:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<ManualFillCredentialItem*>*
                                         credential_items) {
        EXPECT_EQ(credential_items.count, 0u);
        *initial_fetch_done = true;
        return YES;
      }]]);
  OCMExpect([strict_consumer presentActions:[OCMArg isNotNil]]);
  [mediator() fetchPasswordsForOrigin];
  ASSERT_TRUE(base::test::RunUntil([&]() { return *initial_fetch_done; }));
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Case 1: Frame's passkey request is cleared before focusing another
  // same-origin frame without passkeys.
  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(1u)]);
  SimulateFocusInFrame(cleared_frame_ptr, /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  factory->GetDelegateForFrameId(kClearedFrameID)
      ->ClearCredentialsForRequest("req-cleared");

  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(0u)]);
  SimulateFocusInFrame(target_frame_ptr, /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  // Case 2: Frame unloads (destroying its delegate and nulling
  // `_webAuthnDelegate`) before focusing another same-origin frame without
  // passkeys.
  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(1u)]);
  SimulateFocusInFrame(unloaded_frame_ptr, /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);

  frames_manager->RemoveWebFrame(kUnloadedFrameID);

  OCMExpect([strict_consumer presentCredentials:CredentialItemsWithCount(0u)]);
  SimulateFocusInFrame(target_frame_ptr, /*has_user_gesture=*/true);
  EXPECT_OCMOCK_VERIFY(strict_consumer);
}
