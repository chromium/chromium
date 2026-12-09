// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/tailored_security/tailored_security_tab_helper.h"

#import "base/memory/raw_ptr.h"
#import "components/infobars/core/infobar.h"
#import "components/safe_browsing/core/browser/tailored_security_service/tailored_security_service.h"
#import "components/safe_browsing/core/browser/tailored_security_service/tailored_security_service_observer_util.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/infobar_type.h"
#import "ios/chrome/browser/safe_browsing/model/tailored_security/chrome_tailored_security_service.h"
#import "ios/chrome/browser/safe_browsing/model/tailored_security/tailored_security_service_factory.h"
#import "ios/chrome/browser/safe_browsing/model/tailored_security/tailored_security_service_infobar_delegate.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace safe_browsing {

namespace {

// Mock class for TailoredSecurityService.
class MockTailoredSecurityService : public ChromeTailoredSecurityService {
 public:
  MockTailoredSecurityService(ProfileIOS& profile)
      : ChromeTailoredSecurityService(
            IdentityManagerFactory::GetForProfile(profile),
            SyncServiceFactory::GetForProfile(profile),
            profile.GetPrefs(),
            profile.GetSharedURLLoaderFactory()) {}

  MOCK_METHOD0(RemoveQueryRequest, void());
  MOCK_METHOD2(MaybeNotifySyncUser, void(bool, base::Time));

  void CheckQueryRequest() {
    TailoredSecurityService::StartRequest(
        base::BindOnce(&MockTailoredSecurityService::FakeCallback,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  // Methods created to simulate and validate behavior.
  void FakeCallback(bool is_enabled, base::Time previous_update) {}

  base::WeakPtrFactory<MockTailoredSecurityService> weak_ptr_factory_{this};
};

// Starts and finishes a mock navigation successfully.
void PerformFakeNavigation(std::string url, web::FakeWebState* web_state) {
  web::FakeNavigationContext context;
  context.SetUrl(GURL(url));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);
  web_state->OnNavigationStarted(&context);
  web_state->OnNavigationFinished(&context);
}

}  // namespace

class TailoredSecurityTabHelperTest : public PlatformTest {
 protected:
  TailoredSecurityTabHelperTest() {
    TestProfileIOS::Builder test_profile_builder;
    test_profile_builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        SyncServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        TailoredSecurityServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<MockTailoredSecurityService, ProfileIOS&>));
    profile_ = std::move(test_profile_builder).Build();
    web_state_.SetBrowserState(profile_.get());
    // Needed to create InfoBarManager.
    web_state_.SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    TailoredSecurityTabHelper::CreateForWebState(&web_state_, mock_service());
  }

  signin::IdentityManager* GetIdentityManager() {
    return IdentityManagerFactory::GetForProfile(profile_.get());
  }

  MockTailoredSecurityService* mock_service() {
    return static_cast<MockTailoredSecurityService*>(
        TailoredSecurityServiceFactory::GetForProfile(profile_.get()));
  }

  TailoredSecurityTabHelper* tab_helper() {
    return TailoredSecurityTabHelper::FromWebState(&web_state_);
  }

  size_t GetActiveQueryRequest() {
    return mock_service()->active_query_request_;
  }

  bool IsSavedCallbackNull() {
    return mock_service()->saved_callback_.is_null();
  }

  // Configures `web_state` with `profile_`, a `FakeNavigationManager`,
  // `InfoBarManagerImpl`, and `TailoredSecurityTabHelper`. When
  // `create_infobar_manager_first` is true, `InfoBarManagerImpl` is attached
  // before `TailoredSecurityTabHelper` (matching `AttachTabHelpers()`).
  void ConfigureWebState(web::FakeWebState* web_state,
                         bool create_infobar_manager_first) {
    web_state->SetBrowserState(profile_.get());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    if (create_infobar_manager_first) {
      InfoBarManagerImpl::CreateForWebState(web_state);
      TailoredSecurityTabHelper::CreateForWebState(web_state, mock_service());
    } else {
      TailoredSecurityTabHelper::CreateForWebState(web_state, mock_service());
      InfoBarManagerImpl::CreateForWebState(web_state);
    }
  }

  // Creates an `InfoBarIOS` backed by `TailoredSecurityServiceInfobarDelegate`
  // for `web_state`.
  std::unique_ptr<InfoBarIOS> CreateTailoredSecurityInfoBar(
      web::WebState* web_state,
      TailoredSecurityServiceMessageState message_state) {
    return std::make_unique<InfoBarIOS>(
        InfobarType::kInfobarTypeTailoredSecurityService,
        std::make_unique<TailoredSecurityServiceInfobarDelegate>(message_state,
                                                                 web_state));
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
};

// Tests if query request is added when a WebState is shown and removing the
// request when the WebState is hidden.
TEST_F(TailoredSecurityTabHelperTest, QueryRequestOnFocus) {
  PerformFakeNavigation("https://google.com", &web_state_);
  EXPECT_EQ(GetActiveQueryRequest(), 1u);

  EXPECT_CALL(*mock_service(), RemoveQueryRequest());
  tab_helper()->WasHidden(nullptr);
}

// Tests how the tab helper responds to a mock navigation.
TEST_F(TailoredSecurityTabHelperTest, QueryRequestOnNavigation) {
  tab_helper()->WasShown(nullptr);

  PerformFakeNavigation("https://google.com", &web_state_);
  EXPECT_EQ(GetActiveQueryRequest(), 1u);

  EXPECT_CALL(*mock_service(), RemoveQueryRequest());
  PerformFakeNavigation("https://example.com", &web_state_);
}

// Tests how the tab helper responds an observer call for a consented and
// enabled message prompt.
TEST_F(TailoredSecurityTabHelperTest,
       SyncNotificationForConsentedEnabledMessage) {
  InfoBarManagerImpl::CreateForWebState(&web_state_);
  web_state_.WasShown();

  // When a sync notification request is sent and the user is synced, the
  // SafeBrowsingState should automatically change to Enhanced Protection.
  tab_helper()->OnSyncNotificationMessageRequest(/*is_enabled=*/true);
  EXPECT_TRUE(safe_browsing::GetSafeBrowsingState(*profile_->GetPrefs()) ==
              safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
}

// Tests how the tab helper responds an observer call for a consented and
// disabled message prompt.
TEST_F(TailoredSecurityTabHelperTest,
       SyncNotificationForConsentedDisabledMessage) {
  // When a sync notification request is sent and the user is synced, the
  // SafeBrowsingState should automatically change to Standard Protection.
  tab_helper()->OnSyncNotificationMessageRequest(/*is_enabled=*/false);
  EXPECT_TRUE(safe_browsing::GetSafeBrowsingState(*profile_->GetPrefs()) ==
              safe_browsing::SafeBrowsingState::STANDARD_PROTECTION);
}

// Tests that method early returns if the WebState is hidden and doesn't change
// the SafeBrowsingState for sync notifications.
TEST_F(TailoredSecurityTabHelperTest, OnSyncNotificationRequestEarlyReturn) {
  web_state_.WasHidden();

  // When a sync notification request is sent and the user is synced, the
  // SafeBrowsingState should automatically change to Standard Protection.
  tab_helper()->OnSyncNotificationMessageRequest(/*is_enabled=*/true);
  EXPECT_TRUE(safe_browsing::GetSafeBrowsingState(*profile_->GetPrefs()) ==
              safe_browsing::SafeBrowsingState::STANDARD_PROTECTION);
}

// Tests that an infobar is created when the tailored security bit is changed to
// true.
TEST_F(TailoredSecurityTabHelperTest,
       InfoBarCreatedOnTailoredSecurityBitChanged) {
  InfoBarManagerImpl::CreateForWebState(&web_state_);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state_);

  // When a nonsynced in-flow message prompt is triggered, the message prompt
  // should show for the WebState that is currently shown.
  web_state_.WasShown();
  tab_helper()->OnTailoredSecurityBitChanged(/*enabled=*/true,
                                             base::Time::Now());
  EXPECT_EQ(infobar_manager->infobars().size(), 1u);
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kAccountTailoredSecurityShownNotification));
}

// Tests that an infobar is not created when the WebState is hidden.
TEST_F(TailoredSecurityTabHelperTest, InfobarNotCreatedOnHiddenWebState) {
  InfoBarManagerImpl::CreateForWebState(&web_state_);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state_);

  // When a nonsynced in-flow message prompt is triggered, the message prompt
  // should not show for the WebState that is currently hidden.
  web_state_.WasHidden();
  tab_helper()->OnTailoredSecurityBitChanged(/*enabled=*/true,
                                             base::Time::Now());
  EXPECT_EQ(infobar_manager->infobars().size(), 0u);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kAccountTailoredSecurityShownNotification));
}

// Tests that an infobar isn't created when the tailored security bit is changed
// to false.
TEST_F(TailoredSecurityTabHelperTest, EarlyReturnOnTailoredSecurityBitChanged) {
  InfoBarManagerImpl::CreateForWebState(&web_state_);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state_);

  tab_helper()->OnTailoredSecurityBitChanged(/*enabled=*/false,
                                             base::Time::Now());
  EXPECT_EQ(infobar_manager->infobars().size(), 0u);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kAccountTailoredSecurityShownNotification));
}

// Tests that an infobar isn't created when the time difference is greater than
// kThresholdForInFlowNotification.
TEST_F(TailoredSecurityTabHelperTest,
       TailoredSecurityBitChangedAfterFiveMinutes) {
  InfoBarManagerImpl::CreateForWebState(&web_state_);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state_);

  tab_helper()->OnTailoredSecurityBitChanged(
      /*enabled=*/true,
      base::Time::Now() - (kThresholdForInFlowNotification + base::Minutes(1)));
  EXPECT_EQ(infobar_manager->infobars().size(), 0u);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kAccountTailoredSecurityShownNotification));
}

// Test represents receiving a query request while the app is backgrounded and
// checking that no callback was sent.
TEST_F(TailoredSecurityTabHelperTest,
       TailoredSecurityWhenAppBackgroundedNoCallbackSent) {
  tab_helper()->WasShown(nullptr);

  // Represents app backgrounding and disabling querying.
  mock_service()->SetCanQuery(false);
  mock_service()->CheckQueryRequest();
  EXPECT_FALSE(IsSavedCallbackNull());
  PerformFakeNavigation("https://google.com", &web_state_);
  EXPECT_EQ(GetActiveQueryRequest(), 0u);
}

// Test represents receiving a query request while the app is backgrounded,
// storing the callback, and then calling it when the app is re-foregrounds.
TEST_F(TailoredSecurityTabHelperTest,
       TailoredSecuritySettingCanQueryTrueSendsPendingQuery) {
  tab_helper()->WasShown(nullptr);

  // Represents app not backgrounded and working normally.
  mock_service()->CheckQueryRequest();
  EXPECT_TRUE(IsSavedCallbackNull());

  // Represents app backgrounded, receiving a background request, not querying.
  mock_service()->SetCanQuery(false);
  mock_service()->CheckQueryRequest();
  EXPECT_FALSE(IsSavedCallbackNull());
  PerformFakeNavigation("https://google.com", &web_state_);
  EXPECT_EQ(GetActiveQueryRequest(), 0u);

  // Represents app foregrounded and using stored callback.
  mock_service()->SetCanQuery(true);
  EXPECT_TRUE(IsSavedCallbackNull());
}

// Tests that replacing the active infobar clears the tab helper's tracked
// pointer and observation so subsequent infobar updates and `WebState`
// teardown do not use freed memory.
TEST_F(TailoredSecurityTabHelperTest, InfoBarReplacedThenWebStateDestroyed) {
  web::FakeWebState web_state;
  ConfigureWebState(&web_state, /*create_infobar_manager_first=*/true);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state);
  TailoredSecurityTabHelper* helper =
      TailoredSecurityTabHelper::FromWebState(&web_state);

  web_state.WasShown();
  helper->OnSyncNotificationMessageRequest(/*is_enabled=*/true);
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);
  infobars::InfoBar* original_infobar = infobar_manager->infobars()[0];

  // Replaces the active infobar via `AddInfoBar(..., replace_existing=true)`,
  // which fires `OnInfoBarReplaced()` and synchronously deletes
  // `original_infobar`.
  infobars::InfoBar* replaced_infobar = infobar_manager->AddInfoBar(
      CreateTailoredSecurityInfoBar(
          &web_state,
          TailoredSecurityServiceMessageState::kConsentedAndFlowDisabled),
      /*replace_existing=*/true);
  ASSERT_NE(replaced_infobar, nullptr);
  EXPECT_NE(replaced_infobar, original_infobar);
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);

  // Showing another infobar must not reference the freed `original_infobar`.
  helper->OnSyncNotificationMessageRequest(/*is_enabled=*/false);
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);

  // Replaces again so `web_state` teardown exercises `InfoBarManagerImpl`
  // destruction before `TailoredSecurityTabHelper` destruction.
  ASSERT_NE(
      infobar_manager->AddInfoBar(
          CreateTailoredSecurityInfoBar(
              &web_state,
              TailoredSecurityServiceMessageState::kConsentedAndFlowEnabled),
          /*replace_existing=*/true),
      nullptr);
}

// Tests that destroying `InfoBarManagerImpl` before `WebState` resets the
// observation and that subsequent `ShowInfoBar()` calls safely no-op.
TEST_F(TailoredSecurityTabHelperTest, InfoBarManagerDestroyedBeforeWebState) {
  web::FakeWebState web_state;
  ConfigureWebState(&web_state, /*create_infobar_manager_first=*/true);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state);
  TailoredSecurityTabHelper* helper =
      TailoredSecurityTabHelper::FromWebState(&web_state);

  web_state.WasShown();
  helper->OnSyncNotificationMessageRequest(/*is_enabled=*/true);
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);

  // Triggers `InfoBarManagerImpl::WebStateDestroyed()`, which detaches from
  // `WebState` observers and deletes itself via `RemoveUserData()`.
  static_cast<web::WebStateObserver*>(infobar_manager)
      ->WebStateDestroyed(&web_state);
  EXPECT_EQ(InfoBarManagerImpl::FromWebState(&web_state), nullptr);

  // Subsequent notification when no `InfoBarManager` exists should not crash.
  helper->OnSyncNotificationMessageRequest(/*is_enabled=*/false);
}

// Tests that `OnManagerWillBeDestroyed()` resets the `InfoBarManager`
// observation and clears the tracked infobar pointer.
TEST_F(TailoredSecurityTabHelperTest, OnManagerWillBeDestroyedResetsState) {
  InfoBarManagerImpl::CreateForWebState(&web_state_);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state_);

  web_state_.WasShown();
  tab_helper()->OnSyncNotificationMessageRequest(/*is_enabled=*/true);
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);

  tab_helper()->OnManagerWillBeDestroyed(infobar_manager);

  // Showing a new infobar afterwards should re-observe cleanly without hitting
  // a duplicate-observation `CHECK`.
  tab_helper()->OnSyncNotificationMessageRequest(/*is_enabled=*/false);
  EXPECT_EQ(infobar_manager->infobars().size(), 1u);
}

// Tests that `WebStateDestroyed()` resets the `InfoBarManager` observation
// even when `TailoredSecurityTabHelper` is attached before
// `InfoBarManagerImpl`.
TEST_F(TailoredSecurityTabHelperTest,
       WebStateDestroyedBeforeInfoBarManagerResetsObservation) {
  web::FakeWebState web_state;
  ConfigureWebState(&web_state, /*create_infobar_manager_first=*/false);
  InfoBarManagerImpl* infobar_manager =
      InfoBarManagerImpl::FromWebState(&web_state);
  TailoredSecurityTabHelper* helper =
      TailoredSecurityTabHelper::FromWebState(&web_state);

  web_state.WasShown();
  helper->OnSyncNotificationMessageRequest(/*is_enabled=*/true);
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);
}

}  // namespace safe_browsing
