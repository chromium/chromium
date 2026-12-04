// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/model/sync/utils/sync_error_infobar_delegate.h"

#import <memory>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_mock_clock_override.h"
#import "components/infobars/core/infobar.h"
#import "components/infobars/core/infobar_manager.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "components/sync/service/sync_service_utils.h"
#import "components/sync/test/mock_sync_service.h"
#import "google_apis/gaia/google_service_auth_error.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/infobar_utils.h"
#import "ios/chrome/browser/settings/model/sync/utils/sync_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/primary_account_reauth_commands.h"
#import "ios/chrome/browser/shared/public/commands/sync_presenter_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/ios_device_management_error_details.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/models/image_model.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace {

using ::testing::Return;

constexpr SyncErrorInfoBarTrigger kSyncErrorInfoBarTrigger =
    SyncErrorInfoBarTrigger::kNewTabOpened;

const FakeSystemIdentity* kPrimaryIdentity = [FakeSystemIdentity fakeIdentity1];

class MockInfoBarManager : public infobars::InfoBarManager {
 public:
  MockInfoBarManager() = default;
  ~MockInfoBarManager() override = default;

  MOCK_METHOD(void, RemoveInfoBar, (infobars::InfoBar * infobar), (override));
  MOCK_METHOD(int, GetActiveEntryID, (), (override));
  MOCK_METHOD(void,
              OpenURL,
              (const GURL& url,
               ui::mojom::WindowOpenDisposition disposition,
               const std::string& text_fragment),
              (override));
};

class SyncErrorInfobarDelegateTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    presenter_ = OCMStrictProtocolMock(@protocol(SyncPresenterCommands));
    primary_account_reauth_handler_ =
        OCMStrictProtocolMock(@protocol(PrimaryAccountReauthCommands));
    web_state_.SetBrowserState(profile_);
    // Navigation manager is needed for infobar manager.
    web_state_.SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    InfoBarManagerImpl::CreateForWebState(&web_state_);
    fake_system_identity_manager_ =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    authentication_service_ =
        AuthenticationServiceFactory::GetForProfile(profile_);
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY((id)presenter_);
    EXPECT_OCMOCK_VERIFY((id)primary_account_reauth_handler_);
    fake_system_identity_manager_ = nullptr;
    authentication_service_ = nullptr;
    presenter_ = nil;
    primary_account_reauth_handler_ = nil;
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  syncer::MockSyncService* mock_sync_service() {
    return static_cast<syncer::MockSyncService*>(
        SyncServiceFactory::GetForProfile(profile_));
  }

  infobars::InfoBarManager* infobar_manager() {
    return InfoBarManagerImpl::FromWebState(&web_state_);
  }

  // Makes `mock_sync_service()` report a device management error.
  void SetUpDeviceManagementError(bool is_user_actionable) {
    ON_CALL(*mock_sync_service(), GetUserActionableError())
        .WillByDefault(Return(
            syncer::SyncService::UserActionableError::kDeviceManagementError));
    const GoogleServiceAuthError auth_error =
        GoogleServiceAuthError::FromDeviceManagementError(
            std::make_unique<gaia::IOSDeviceManagementErrorDetails>(
                @{}, is_user_actionable));
    ON_CALL(*mock_sync_service(), GetAuthError())
        .WillByDefault(Return(auth_error));
  }

  // Expects `delegate` to show the device management error message without a
  // title, along with the button labeled by `expected_button_label_id`.
  void ExpectDeviceManagementErrorInfoBar(
      const SyncErrorInfoBarDelegate& delegate,
      int expected_button_label_id) {
    EXPECT_TRUE(delegate.GetTitleText().empty());
    EXPECT_EQ(
        delegate.GetMessageText(),
        l10n_util::GetStringUTF16(
            IDS_IOS_IDENTITY_ERROR_INFOBAR_DEVICE_MANAGEMENT_SERVICES_UNAVAILABLE_MESSAGE));
    EXPECT_EQ(delegate.GetButtonLabel(SyncErrorInfoBarDelegate::BUTTON_OK),
              l10n_util::GetStringUTF16(expected_button_label_id));
  }

  web::WebTaskEnvironment task_environment_;
  // ScopedTestingLocalState needed for the authentication service.
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<FakeSystemIdentityManager> fake_system_identity_manager_;
  raw_ptr<AuthenticationService> authentication_service_;
  id<SyncPresenterCommands> presenter_;
  id<PrimaryAccountReauthCommands> primary_account_reauth_handler_;
  base::HistogramTester histogram_tester_;
  base::ScopedMockClockOverride scoped_clock_;
  web::FakeWebState web_state_;
};

TEST_F(SyncErrorInfobarDelegateTest, SyncServiceSignInNeedsUpdate) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::kSignInNeedsUpdate));

  OCMExpect([primary_account_reauth_handler_
      showPrimaryAccountReauthWithAccessPoint:signin_metrics::AccessPoint::
                                                  kReauthInfoBar
                            reauthAccessPoint:signin_metrics::
                                                  ReauthAccessPoint::
                                                      kReauthInfoBar]);
  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  EXPECT_TRUE(delegate->Accept());
}

// Tests that the user sign-out while the infobar is displayed, check that
// nothing occurs when accept is called.
TEST_F(SyncErrorInfobarDelegateTest, SyncServiceSignInNeedsUpdateAndSignout) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::kSignInNeedsUpdate));

  auto delegate_unique_ptr = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  SyncErrorInfoBarDelegate* delegate = delegate_unique_ptr.get();
  // The infobar must be set, otherwise the delegate believes the infobar is
  // being stopped.
  infobars::InfoBar infobar(std::move(delegate_unique_ptr));

  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::kNone));
  delegate->OnStateChanged(mock_sync_service());

  // The actual test here is that `presenter_` and
  // `primary_account_reauth_handler_` are not called on anything. They are
  // strict mocks, so any call on them would cause the test to fail.

  EXPECT_FALSE(delegate->Accept());
}

TEST_F(SyncErrorInfobarDelegateTest, SyncServiceUnrecoverableError) {
  fake_system_identity_manager_->AddIdentity(kPrimaryIdentity);
  authentication_service_->SignIn(kPrimaryIdentity,
                                  signin_metrics::AccessPoint::kStartPage);
  OCMExpect([presenter_ showAccountSettings]);
  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  EXPECT_TRUE(delegate->Accept());
}

TEST_F(SyncErrorInfobarDelegateTest, SyncServiceNeedsPassphrase) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::kNeedsPassphrase));

  OCMExpect([presenter_ showSyncPassphraseSettings]);
  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  EXPECT_TRUE(delegate->Accept());
}

TEST_F(SyncErrorInfobarDelegateTest, SyncServiceNeedsTrustedVaultKey) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::
                                kNeedsTrustedVaultKeyForEverything));

  OCMExpect([presenter_
      showTrustedVaultReauthForFetchKeysWithTrigger:
          trusted_vault::TrustedVaultUserActionTriggerForUMA::kNewTabPageInfobar
                                         completion:nil]);
  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  EXPECT_TRUE(delegate->Accept());
}

TEST_F(SyncErrorInfobarDelegateTest,
       SyncServiceTrustedVaultRecoverabilityDegraded) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::
                     kTrustedVaultRecoverabilityDegradedForEverything));

  OCMExpect([presenter_
      showTrustedVaultReauthForDegradedRecoverabilityWithTrigger:
          trusted_vault::TrustedVaultUserActionTriggerForUMA::kNewTabPageInfobar
                                                      completion:nil]);
  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  EXPECT_TRUE(delegate->Accept());
}

TEST_F(SyncErrorInfobarDelegateTest, SyncServiceBookmarksLimitExceeded) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(Return(
          syncer::SyncService::UserActionableError::kBookmarksLimitExceeded));

  OCMExpect([presenter_ showBookmarksLimitExceededHelp]);
  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  EXPECT_FALSE(delegate->GetTitleText().empty());
  EXPECT_FALSE(delegate->GetMessageText().empty());
  EXPECT_FALSE(
      delegate->GetButtonLabel(SyncErrorInfoBarDelegate::BUTTON_OK).empty());
  EXPECT_TRUE(delegate->Accept());
}

// Tests that a user-actionable device management error infobar has no title,
// uses the expected message, and shows the "Fix now" button.
TEST_F(SyncErrorInfobarDelegateTest,
       SyncServiceDeviceManagementErrorUserActionable) {
  SetUpDeviceManagementError(/*is_user_actionable=*/true);

  SyncErrorInfoBarDelegate delegate(profile_.get(), presenter_,
                                    primary_account_reauth_handler_,
                                    kSyncErrorInfoBarTrigger);

  ExpectDeviceManagementErrorInfoBar(
      delegate,
      IDS_IOS_IDENTITY_ERROR_INFOBAR_DEVICE_MANAGEMENT_REQUIRED_FIX_NOW_BUTTON);
}

// Tests that a non-user-actionable device management error infobar has no
// title, uses the expected message, and shows the "Learn more" button.
TEST_F(SyncErrorInfobarDelegateTest,
       SyncServiceDeviceManagementErrorNotUserActionable) {
  SetUpDeviceManagementError(/*is_user_actionable=*/false);

  SyncErrorInfoBarDelegate delegate(profile_.get(), presenter_,
                                    primary_account_reauth_handler_,
                                    kSyncErrorInfoBarTrigger);

  ExpectDeviceManagementErrorInfoBar(
      delegate,
      IDS_IOS_IDENTITY_ERROR_INFOBAR_DEVICE_MANAGEMENT_REQUIRED_LEARN_MORE_BUTTON);
}

TEST_F(SyncErrorInfobarDelegateTest, LogsMetricOnDismissal) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::
                                kNeedsTrustedVaultKeyForPasswords));

  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  delegate->InfoBarDismissed();
  constexpr int kSyncNeedsTrustedVaultKeyBucket = 6;
  histogram_tester_.ExpectUniqueSample("Sync.SyncErrorInfobarDismissed",
                                       kSyncNeedsTrustedVaultKeyBucket,
                                       /*count=*/1);
}

TEST_F(SyncErrorInfobarDelegateTest, InfobarNotCreatedBeforeTimeoutEnds) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::
                                kNeedsTrustedVaultKeyForPasswords));

  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  // Trigger recording last infobar dismissal time. Advance the time close to
  // the timeout, but still before. Double check it is not displayed again.
  delegate->InfoBarDismissed();
  scoped_clock_.Advance(kSyncErrorInfobarTimeout - base::Minutes(1));
  EXPECT_FALSE(SyncErrorInfoBarDelegate::Create(
      infobar_manager(), profile_.get(), presenter_,
      primary_account_reauth_handler_, kSyncErrorInfoBarTrigger));
}

TEST_F(SyncErrorInfobarDelegateTest, InfobarCreatedAgainAfterTimeout) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::
                                kNeedsTrustedVaultKeyForPasswords));

  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  // Trigger recording last infobar dismissal time. Advance the time after the
  // timeout is over and confirm it is created again.
  delegate->InfoBarDismissed();
  scoped_clock_.Advance(kSyncErrorInfobarTimeout + base::Minutes(1));
  EXPECT_TRUE(SyncErrorInfoBarDelegate::Create(
      infobar_manager(), profile_.get(), presenter_,
      primary_account_reauth_handler_, kSyncErrorInfoBarTrigger));
}

// Tests that after the infobar is ignored by the user and dismissed by timeout,
// the separate timeout kicks in to not display infobar for a defined period.
TEST_F(SyncErrorInfobarDelegateTest, InfobarTimeoutActiveAfterIgnoredByUser) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::
                                kNeedsTrustedVaultKeyForPasswords));

  auto delegate = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);

  // Inform delegate that the infobar was dismissed through its timeout.
  delegate->InfoBarDismissedByTimeout();

  // Advance the time right before `kSyncErrorInfobarTimeout` runs out and check
  // that infobar is not created.
  scoped_clock_.Advance(kSyncErrorInfobarTimeout - base::Minutes(1));
  EXPECT_FALSE(SyncErrorInfoBarDelegate::Create(
      infobar_manager(), profile_.get(), presenter_,
      primary_account_reauth_handler_, kSyncErrorInfoBarTrigger));

  // Advance the time past the `kSyncErrorInfobarTimeout`. Confirm that infobar
  // is created now.
  scoped_clock_.Advance(base::Minutes(2));
  EXPECT_TRUE(SyncErrorInfoBarDelegate::Create(
      infobar_manager(), profile_.get(), presenter_,
      primary_account_reauth_handler_, kSyncErrorInfoBarTrigger));
}

// Tests that the infobar is automatically dismissed if the primary identity is
// removed.
TEST_F(SyncErrorInfobarDelegateTest, InfobarAutoDismissAfterSignOut) {
  ON_CALL(*mock_sync_service(), GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::kSignInNeedsUpdate));

  OCMExpect([primary_account_reauth_handler_
      showPrimaryAccountReauthWithAccessPoint:signin_metrics::AccessPoint::
                                                  kReauthInfoBar
                            reauthAccessPoint:signin_metrics::
                                                  ReauthAccessPoint::
                                                      kReauthInfoBar]);
  auto delegate_unique_ptr = std::make_unique<SyncErrorInfoBarDelegate>(
      profile_.get(), presenter_, primary_account_reauth_handler_,
      kSyncErrorInfoBarTrigger);
  SyncErrorInfoBarDelegate* delegate = delegate_unique_ptr.get();
  // The infobar must be set, otherwise the delegate believes the infobar is
  // being stopped.
  infobars::InfoBar* info_bar =
      new infobars::InfoBar(std::move(delegate_unique_ptr));
  testing::NiceMock<MockInfoBarManager> mock_infobar_manager;
  info_bar->SetOwner(&mock_infobar_manager);

  EXPECT_TRUE(delegate->Accept());
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("gaia"), "person@example.org").Build();
  signin::PrimaryAccountChangeEvent::State previous_state(
      account_info.GetCoreAccountInfo(), signin::ConsentLevel::kSignin);
  signin::PrimaryAccountChangeEvent::State current_state;
  signin::PrimaryAccountChangeEvent event_details(
      previous_state, current_state, signin_metrics::ProfileSignout::kTest);
  EXPECT_CALL(mock_infobar_manager, RemoveInfoBar(info_bar)).Times(1);
  delegate->OnPrimaryAccountChanged(event_details);
  // This destroyes `info_bar`.
  info_bar->CloseSoon();
  info_bar = nullptr;
}

}  // namespace
