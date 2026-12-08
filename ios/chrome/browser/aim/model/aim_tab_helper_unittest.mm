// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/aim/model/aim_tab_helper.h"

#import "base/memory/ptr_util.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/omnibox/browser/mock_aim_eligibility_service.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/prefs/pref_service.h"
#import "components/search_engines/template_url_service.h"
#import "components/search_engines/template_url_service_observer.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/aim/model/mock_ios_chrome_aim_eligibility_service.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

class AimTabHelperTest : public PlatformTest {
 protected:
  AimTabHelperTest() {
    scoped_feature_list_.InitAndEnableFeature(
        omnibox::kAimUrlNavigationFetchEnabled);

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeAimEligibilityServiceFactory::GetInstance(),
        base::BindOnce(
            &MockIOSChromeAimEligibilityService::CreateTestingProfileService));
    builder.AddTestingFactory(TipsManagerIOSFactory::GetInstance(),
                              TipsManagerIOSFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();

    web_state_.SetBrowserState(profile_.get());
    AimTabHelper::CreateForWebState(&web_state_);

    aim_eligibility_service_ = static_cast<MockIOSChromeAimEligibilityService*>(
        IOSChromeAimEligibilityServiceFactory::GetForProfile(profile_.get()));

    template_url_service_ =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
    template_url_service_->Load();

    // Add default search provider
    TemplateURLData data;
    data.SetShortName(u"Test");
    data.SetKeyword(u"test");
    data.SetURL("https://www.google.com/search?q={searchTerms}");
    TemplateURL* template_url =
        template_url_service_->Add(std::make_unique<TemplateURL>(data));
    template_url_service_->SetUserSelectedDefaultSearchProvider(template_url);
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
  raw_ptr<MockIOSChromeAimEligibilityService> aim_eligibility_service_;
  raw_ptr<TemplateURLService> template_url_service_;
};

// Tests that navigation to a non-HTTP/HTTPS URL does not fetch eligibility.
TEST_F(AimTabHelperTest, DidFinishNavigation_NotHttpOrHttps) {
  EXPECT_CALL(*aim_eligibility_service_, FetchEligibility(testing::_)).Times(0);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("chrome://version"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that same-document navigation does not fetch eligibility.
TEST_F(AimTabHelperTest, DidFinishNavigation_SameDocument) {
  EXPECT_CALL(*aim_eligibility_service_, FetchEligibility(testing::_)).Times(0);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(true);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that a navigation that hasn't committed does not fetch eligibility.
TEST_F(AimTabHelperTest, DidFinishNavigation_NotCommitted) {
  EXPECT_CALL(*aim_eligibility_service_, FetchEligibility(testing::_)).Times(0);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test"));
  context.SetHasCommitted(false);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that when feature is disabled, it does not fetch eligibility.
TEST_F(AimTabHelperTest, DidFinishNavigation_FeatureDisabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(
      omnibox::kAimUrlNavigationFetchEnabled);

  EXPECT_CALL(*aim_eligibility_service_, FetchEligibility(testing::_)).Times(0);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that when aim eligible service says not eligible, it does not fetch.
TEST_F(AimTabHelperTest, DidFinishNavigation_NotAimEligible) {
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillOnce(testing::Return(false));
  EXPECT_CALL(*aim_eligibility_service_, FetchEligibility(testing::_)).Times(0);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that when the URL is not a search URL, it does not fetch.
TEST_F(AimTabHelperTest, DidFinishNavigation_NotSearchUrl) {
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*aim_eligibility_service_, FetchEligibility(testing::_)).Times(0);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.example.com"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that when it lacks AIM URL params, it does not fetch.
TEST_F(AimTabHelperTest, DidFinishNavigation_NoAimUrlParams) {
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*aim_eligibility_service_, HasAimUrlParams(testing::_))
      .WillOnce(testing::Return(false));
  EXPECT_CALL(*aim_eligibility_service_, FetchEligibility(testing::_)).Times(0);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that eligibility is fetched on a valid search navigation.
TEST_F(AimTabHelperTest, DidFinishNavigation_FetchesEligibility) {
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*aim_eligibility_service_, HasAimUrlParams(testing::_))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(
      *aim_eligibility_service_,
      FetchEligibility(AimEligibilityService::RequestSource::kAimUrlNavigation))
      .Times(1);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
}

// Tests that MobileAIModeSearchPerformed is recorded when navigating to an AIM
// search URL and not duplicated on same-URL ref navigations.
TEST_F(AimTabHelperTest, DidFinishNavigation_RecordsActionForAimUrl) {
  base::UserActionTester user_action_tester;

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("MobileAIModeSearchPerformed"));

  // Navigating to the same URL with a fragment should not record again.
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50#section"));
  context.SetIsSameDocument(true);
  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("MobileAIModeSearchPerformed"));
}

// Tests that MobileAIModeSearchPerformed is not recorded for a zero-state AIM
// URL, and is recorded on a subsequent same-document AIM search navigation.
TEST_F(AimTabHelperTest,
       DidFinishNavigation_DoesNotRecordActionForZeroStateAimUrl) {
  base::UserActionTester user_action_tester;

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?udm=50"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
  EXPECT_EQ(0,
            user_action_tester.GetActionCount("MobileAIModeSearchPerformed"));

  // Submitting a query on the AIM page via same-document navigation should
  // record the action.
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50"));
  context.SetIsSameDocument(true);
  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("MobileAIModeSearchPerformed"));
}

// Tests that `kAIModeUsed` is fired on committed AIM URL navigation and not
// fired again on same-URL fragment changes.
TEST_F(AimTabHelperTest, DidFinishNavigation_NotifiesTipsManagerForAimUrl) {
  TipsManagerIOS* tips_manager =
      TipsManagerIOSFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(tips_manager);
  EXPECT_FALSE(tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kAIModeUsed));

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);
  EXPECT_TRUE(tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kAIModeUsed));

  const base::DictValue* signal_data =
      profile_->GetPrefs()
          ->GetDict(segmentation_platform::kTipsSignalHistory)
          .FindDict(segmentation_platform::tips_manager::signals::kAIModeUsed);
  ASSERT_TRUE(signal_data);
  EXPECT_EQ(1, signal_data->FindInt(segmentation_platform::kTotalOccurrences));

  // Navigating to the same URL with a fragment should not notify again.
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50#section"));
  context.SetIsSameDocument(true);
  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);

  signal_data =
      profile_->GetPrefs()
          ->GetDict(segmentation_platform::kTipsSignalHistory)
          .FindDict(segmentation_platform::tips_manager::signals::kAIModeUsed);
  ASSERT_TRUE(signal_data);
  EXPECT_EQ(1, signal_data->FindInt(segmentation_platform::kTotalOccurrences));
}

// Tests that `kAIModeUsed` is not fired on non-AIM URLs, uncommitted AIM
// navigations, or zero-state AIM URLs.
TEST_F(AimTabHelperTest,
       DidFinishNavigation_DoesNotNotifyTipsManagerForNonAimOrZeroStateUrl) {
  TipsManagerIOS* tips_manager =
      TipsManagerIOSFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(tips_manager);

  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  // Non-AIM page navigation.
  context.SetUrl(GURL("https://www.example.com"));
  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);

  // Standard Google search without AIM parameter.
  context.SetUrl(GURL("https://www.google.com/search?q=test"));
  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);

  // Uncommitted AIM navigation.
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50"));
  context.SetHasCommitted(false);
  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);

  // Zero-state AIM URL without a query.
  context.SetUrl(GURL("https://www.google.com/search?udm=50"));
  context.SetHasCommitted(true);
  AimTabHelper::FromWebState(&web_state_)
      ->DidFinishNavigation(&web_state_, &context);

  EXPECT_FALSE(tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kAIModeUsed));
}

// Tests that `kAIModeUsed` is not fired for off-the-record profiles even when
// a `TipsManagerIOS` instance exists for the off-the-record profile.
TEST_F(AimTabHelperTest,
       DidFinishNavigation_DoesNotNotifyTipsManagerForOffTheRecordProfile) {
  TestProfileIOS* otr_profile =
      profile_->CreateOffTheRecordProfileWithTestingFactories(
          {TestProfileIOS::TestingFactory{
              TipsManagerIOSFactory::GetInstance(),
              TipsManagerIOSFactory::GetDefaultFactory()}});
  TipsManagerIOS* otr_tips_manager =
      TipsManagerIOSFactory::GetForProfile(otr_profile);
  ASSERT_TRUE(otr_tips_manager);
  TipsManagerIOS* regular_tips_manager =
      TipsManagerIOSFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(regular_tips_manager);

  web::FakeWebState otr_web_state;
  otr_web_state.SetBrowserState(otr_profile);
  AimTabHelper::CreateForWebState(&otr_web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&otr_web_state)
      ->DidFinishNavigation(&otr_web_state, &context);

  EXPECT_FALSE(otr_tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kAIModeUsed));
  EXPECT_FALSE(regular_tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kAIModeUsed));
}

// Tests that `DidFinishNavigation` handles a null `TipsManagerIOS` safely.
TEST_F(AimTabHelperTest, DidFinishNavigation_SafeWhenTipsManagerIsNull) {
  std::unique_ptr<TestProfileIOS> profile_without_tips_manager =
      TestProfileIOS::Builder().Build();
  ASSERT_EQ(nullptr, TipsManagerIOSFactory::GetForProfile(
                         profile_without_tips_manager.get()));

  web::FakeWebState web_state;
  web_state.SetBrowserState(profile_without_tips_manager.get());
  AimTabHelper::CreateForWebState(&web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.google.com/search?q=test&udm=50"));
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);

  AimTabHelper::FromWebState(&web_state)
      ->DidFinishNavigation(&web_state, &context);
}
