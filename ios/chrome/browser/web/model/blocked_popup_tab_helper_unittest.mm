// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/blocked_popup_tab_helper.h"

#import <string>

#import "base/i18n/language_tag.h"
#import "base/memory/ptr_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/infobars/core/confirm_infobar_delegate.h"
#import "components/infobars/core/infobar.h"
#import "components/infobars/core/infobar_delegate.h"
#import "components/infobars/core/infobar_manager.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/infobars/model/confirm_infobar_metrics_recorder.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/test/scoped_application_locale.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "url/gurl.h"
#import "url/url_constants.h"

using web::WebState;

// Test fixture for BlockedPopupTabHelper class.
class BlockedPopupTabHelperTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView();
    web_state_->SetKeepRenderProcessAlive(true);
    web_state_->SetDelegate(&web_state_delegate_);

    // Match the production attach order, so that `InfoBarManagerImpl` observes
    // navigations before `BlockedPopupTabHelper`.
    InfoBarManagerImpl::CreateForWebState(web_state());
    BlockedPopupTabHelper::CreateForWebState(web_state());
  }

  // Returns true if InfoBarManager is being observed.
  bool IsObservingSources() {
    return GetBlockedPopupTabHelper()->scoped_observation_.IsObserving();
  }

  // Returns BlockedPopupTabHelper that is being tested.
  BlockedPopupTabHelper* GetBlockedPopupTabHelper() {
    return BlockedPopupTabHelper::FromWebState(web_state());
  }

  // Returns InfoBarManager attached to `web_state()`.
  infobars::InfoBarManager* GetInfobarManager() {
    return InfoBarManagerImpl::FromWebState(web_state());
  }

  web::WebState* web_state() { return web_state_.get(); }

  // Returns a `FakeWebState` with an empty `FakeNavigationManager` and a
  // `BlockedPopupTabHelper`, plus an `InfoBarManagerImpl` if
  // `with_infobar_manager` is true.
  std::unique_ptr<web::FakeWebState> CreateFakeWebState(
      bool with_infobar_manager) {
    auto fake_web_state = std::make_unique<web::FakeWebState>();
    fake_web_state->SetBrowserState(profile_.get());
    fake_web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    if (with_infobar_manager) {
      InfoBarManagerImpl::CreateForWebState(fake_web_state.get());
    }
    BlockedPopupTabHelper::CreateForWebState(fake_web_state.get());
    return fake_web_state;
  }

  // Notifies the observers of `fake_web_state` that a navigation finished.
  void FinishNavigation(web::FakeWebState* fake_web_state,
                        bool has_committed,
                        bool is_same_document) {
    web::FakeNavigationContext context;
    context.SetWebState(fake_web_state);
    context.SetHasCommitted(has_committed);
    context.SetIsSameDocument(is_same_document);
    fake_web_state->OnNavigationFinished(&context);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;
  web::FakeWebStateDelegate web_state_delegate_;
};

// Tests ShouldBlockPopup method. This test changes content settings without
// restoring them back, which is fine because changes do not persist across test
// runs.
TEST_F(BlockedPopupTabHelperTest, ShouldBlockPopup) {
  const GURL source_url1("https://source-url1");
  EXPECT_TRUE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url1));

  // Allow popups for `source_url1`.
  scoped_refptr<HostContentSettingsMap> settings_map(
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get()));
  settings_map->SetContentSettingCustomScope(
      ContentSettingsPattern::FromURL(source_url1),
      ContentSettingsPattern::Wildcard(), ContentSettingsType::POPUPS,
      CONTENT_SETTING_ALLOW);

  EXPECT_FALSE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url1));
  const GURL source_url2("https://source-url2");
  EXPECT_TRUE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url2));

  // Allow all popups.
  settings_map->SetDefaultContentSetting(ContentSettingsType::POPUPS,
                                         CONTENT_SETTING_ALLOW);

  EXPECT_FALSE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url1));
  EXPECT_FALSE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url2));
}

// Tests that allowing blocked popup opens a child window and allows future
// popups for the source url.
TEST_F(BlockedPopupTabHelperTest, AllowBlockedPopup) {
  const GURL source_url("https://source-url");
  ASSERT_TRUE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url));

  // Block popup.
  const GURL target_url("https://target-url");
  web::Referrer referrer(source_url, web::ReferrerPolicyDefault);
  GetBlockedPopupTabHelper()->HandlePopup(target_url, referrer);

  // Allow blocked popup.
  ASSERT_EQ(1U, GetInfobarManager()->infobars().size());
  infobars::InfoBar* infobar = GetInfobarManager()->infobars()[0];
  auto* delegate = infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);
  ASSERT_FALSE(web_state_delegate_.last_open_url_request());
  delegate->Accept();

  // Verify that popups are allowed for `test_url`.
  EXPECT_FALSE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url));

  // Verify that child window was open.
  auto* open_url_request = web_state_delegate_.last_open_url_request();
  ASSERT_TRUE(open_url_request);
  EXPECT_EQ(web_state(), open_url_request->web_state);
  WebState::OpenURLParams params = open_url_request->params;
  EXPECT_EQ(target_url, params.url);
  EXPECT_EQ(source_url, params.referrer.url);
  EXPECT_EQ(web::ReferrerPolicyDefault, params.referrer.policy);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewPopup, params.disposition);
  EXPECT_TRUE(
      PageTransitionCoreTypeIs(params.transition, ui::PAGE_TRANSITION_LINK));
  EXPECT_TRUE(params.is_renderer_initiated);
}

// Tests that destroying WebState while Infobar is presented does not crash.
TEST_F(BlockedPopupTabHelperTest, DestroyWebState) {
  const GURL source_url("https://source-url");
  ASSERT_TRUE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url));

  // Block popup.
  const GURL target_url("https://target-url");
  web::Referrer referrer(source_url, web::ReferrerPolicyDefault);
  GetBlockedPopupTabHelper()->HandlePopup(target_url, referrer);

  // Verify that destroying WebState does not crash.
  web_state_.reset();
}

// Tests that a popup blocked while a browser-initiated navigation to a
// different page is in flight does not outlive that navigation.
TEST_F(BlockedPopupTabHelperTest, ExpirePopupBlockedDuringPendingNavigation) {
  const GURL source_url("https://source-url");
  web::test::LoadHtml(@"<html><body></body></html>", source_url, web_state());

  // Start a navigation away from the page. The page stays displayed, and can
  // still request popups, until the navigation commits. Note that about:blank
  // skips the last committed item trust check that a cross-origin navigation
  // goes through; that path also yields an ID that differs from the committing
  // item's.
  web::test::LoadUrl(web_state(), GURL(url::kAboutBlankURL));
  ASSERT_TRUE(web_state()->IsLoading());
  ASSERT_TRUE(web_state()->GetNavigationManager()->GetPendingItem());

  // Block popup.
  const GURL target_url("https://target-url");
  web::Referrer referrer(source_url, web::ReferrerPolicyDefault);
  GetBlockedPopupTabHelper()->HandlePopup(target_url, referrer);
  ASSERT_EQ(1U, GetInfobarManager()->infobars().size());
  ASSERT_EQ(1U, GetBlockedPopupTabHelper()->GetBlockedPopupCount());

  // Verify that the infobar and the blocked popup are gone once the navigation
  // commits.
  ASSERT_TRUE(web::test::WaitForPageToFinishLoading(web_state()));
  EXPECT_EQ(0U, GetInfobarManager()->infobars().size());
  EXPECT_EQ(0U, GetBlockedPopupTabHelper()->GetBlockedPopupCount());
  EXPECT_FALSE(IsObservingSources());
}

// Tests that blocked popups and their infobar are cleared when a
// cross-document navigation commits, even if the infobar does not expire.
TEST_F(BlockedPopupTabHelperTest, ClearBlockedPopupsOnCommittedNavigation) {
  // With no committed item, `InfoBarManagerImpl` never expires infobars, so
  // only `BlockedPopupTabHelper`'s own `WebStateObserver` can clear them.
  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateFakeWebState(/*with_infobar_manager=*/true);
  BlockedPopupTabHelper* helper =
      BlockedPopupTabHelper::FromWebState(fake_web_state.get());
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(fake_web_state.get());

  helper->HandlePopup(GURL("https://target-url"), web::Referrer());
  ASSERT_EQ(1U, helper->GetBlockedPopupCount());
  ASSERT_EQ(1U, infobar_manager->infobars().size());

  FinishNavigation(fake_web_state.get(), /*has_committed=*/false,
                   /*is_same_document=*/false);
  EXPECT_EQ(1U, helper->GetBlockedPopupCount());
  EXPECT_EQ(1U, infobar_manager->infobars().size());

  FinishNavigation(fake_web_state.get(), /*has_committed=*/true,
                   /*is_same_document=*/true);
  EXPECT_EQ(1U, helper->GetBlockedPopupCount());
  EXPECT_EQ(1U, infobar_manager->infobars().size());

  FinishNavigation(fake_web_state.get(), /*has_committed=*/true,
                   /*is_same_document=*/false);
  EXPECT_EQ(0U, helper->GetBlockedPopupCount());
  EXPECT_EQ(0U, infobar_manager->infobars().size());
}

// Tests that blocked popups are cleared when a cross-document navigation
// commits even if no infobar could be shown for them.
TEST_F(BlockedPopupTabHelperTest,
       ClearBlockedPopupsWithoutInfoBarOnCommittedNavigation) {
  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateFakeWebState(/*with_infobar_manager=*/false);
  BlockedPopupTabHelper* helper =
      BlockedPopupTabHelper::FromWebState(fake_web_state.get());

  helper->HandlePopup(GURL("https://target-url"), web::Referrer());
  ASSERT_EQ(1U, helper->GetBlockedPopupCount());

  FinishNavigation(fake_web_state.get(), /*has_committed=*/true,
                   /*is_same_document=*/false);
  EXPECT_EQ(0U, helper->GetBlockedPopupCount());
}

// Tests that an infobar is added to the infobar manager when
// BlockedPopupTabHelper::HandlePopup() is called.
TEST_F(BlockedPopupTabHelperTest, ShowAndDismissInfoBar) {
  // Check that there are no infobars showing and no registered observers.
  EXPECT_EQ(0U, GetInfobarManager()->infobars().size());
  EXPECT_FALSE(IsObservingSources());

  // Call `HandlePopup` to show an infobar.
  const GURL test_url("https://popups.example.com");
  GetBlockedPopupTabHelper()->HandlePopup(test_url, web::Referrer());
  ASSERT_EQ(1U, GetInfobarManager()->infobars().size());
  EXPECT_TRUE(IsObservingSources());

  // Dismiss the infobar and check that the tab helper no longer has any
  // registered observers.
  GetInfobarManager()->infobars()[0]->RemoveSelf();
  EXPECT_EQ(0U, GetInfobarManager()->infobars().size());
  EXPECT_FALSE(IsObservingSources());
}

// Tests that a second blocked popup replaces the existing infobar instead of
// adding a new one, and that both popups are kept.
TEST_F(BlockedPopupTabHelperTest, ReplaceInfoBarOnSecondPopup) {
  // Call `HandlePopup` to show an infobar.
  const GURL test_url1("https://popups1.example.com");
  GetBlockedPopupTabHelper()->HandlePopup(test_url1, web::Referrer());
  ASSERT_EQ(1U, GetInfobarManager()->infobars().size());

  // Call `HandlePopup` again while the infobar is showing, which replaces the
  // existing infobar.
  const GURL test_url2("https://popups2.example.com");
  GetBlockedPopupTabHelper()->HandlePopup(test_url2, web::Referrer());
  EXPECT_EQ(1U, GetInfobarManager()->infobars().size());
  EXPECT_EQ(2U, GetBlockedPopupTabHelper()->GetBlockedPopups().size());
  EXPECT_TRUE(IsObservingSources());
}

// Tests that the Infobar presentation and dismissal histograms are recorded
// correctly.
TEST_F(BlockedPopupTabHelperTest, RecordDismissMetrics) {
  base::HistogramTester histogram_tester;

  // Call `HandlePopup` to show an infobar and check that the Presented
  // histogram was recorded correctly.
  const GURL test_url("https://popups.example.com");
  GetBlockedPopupTabHelper()->HandlePopup(test_url, web::Referrer());
  ASSERT_EQ(1U, GetInfobarManager()->infobars().size());
  histogram_tester.ExpectUniqueSample(
      "Mobile.Messages.Confirm.Event.ConfirmInfobarTypeBlockPopups",
      static_cast<base::HistogramBase::Sample32>(
          MobileMessagesConfirmInfobarEvents::Presented),
      1);

  // Dismiss the infobar and check that the Dismiss histogram was recorded
  // correctly.
  GetInfobarManager()->infobars()[0]->delegate()->InfoBarDismissed();
  histogram_tester.ExpectBucketCount(
      kInfobarTypeBlockPopupsEventHistogram,
      static_cast<base::HistogramBase::Sample32>(
          MobileMessagesConfirmInfobarEvents::Dismissed),
      1);
}

// Tests that the Infobar accept histogram is recorded correctly.
TEST_F(BlockedPopupTabHelperTest, RecordAcceptMetrics) {
  base::HistogramTester histogram_tester;
  const GURL source_url("https://source-url");
  ASSERT_TRUE(GetBlockedPopupTabHelper()->ShouldBlockPopup(source_url));

  // Block popup.
  const GURL target_url("https://target-url");
  web::Referrer referrer(source_url, web::ReferrerPolicyDefault);
  GetBlockedPopupTabHelper()->HandlePopup(target_url, referrer);

  // Accept the infobar and check that the Accepted histogram was recorded
  // correctly.
  ASSERT_EQ(1U, GetInfobarManager()->infobars().size());
  auto* delegate = GetInfobarManager()
                       ->infobars()[0]
                       ->delegate()
                       ->AsConfirmInfoBarDelegate();
  delegate->Accept();
  histogram_tester.ExpectBucketCount(
      kInfobarTypeBlockPopupsEventHistogram,
      static_cast<base::HistogramBase::Sample32>(
          MobileMessagesConfirmInfobarEvents::Accepted),
      1);
}

// Tests that the blocked popup infobar message is translated, and that numbers
// greater than 1000 use the grouping separators and digits of the locale.
TEST_F(BlockedPopupTabHelperTest, MessageTextFormattedAcrossLocales) {
  const GURL target_url("https://target-url");
  for (int i = 0; i < 1234; ++i) {
    GetBlockedPopupTabHelper()->HandlePopup(target_url, web::Referrer());
  }

  ASSERT_EQ(1U, GetInfobarManager()->infobars().size());
  auto* delegate = GetInfobarManager()
                       ->infobars()[0]
                       ->delegate()
                       ->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  {
    ui::test::ScopedApplicationLocale locale(
        base::i18n::GetKnownLanguageTag("en-US"));
    EXPECT_EQ(u"Pop-ups blocked (1,234)", delegate->GetMessageText());
  }
  {
    ui::test::ScopedApplicationLocale locale(
        base::i18n::GetKnownLanguageTag("fr"));
    EXPECT_EQ(u"Pop-up bloqués (1\u202f234)", delegate->GetMessageText());
  }
  {
    ui::test::ScopedApplicationLocale locale(
        base::i18n::GetKnownLanguageTag("de"));
    EXPECT_EQ(u"Pop-ups blockiert (1.234)", delegate->GetMessageText());
  }
  {
    ui::test::ScopedApplicationLocale locale(
        base::i18n::GetKnownLanguageTag("ja"));
    EXPECT_EQ(u"ブロックしたポップアップ: 1,234", delegate->GetMessageText());
  }
  {
    // Note: Arabic in Egypt (`ar-EG`) uses Arabic-Indic digits (U+066x),
    // whereas generic Arabic (`ar`) uses European digits in Chromium's ICU
    // data.
    ui::test::ScopedApplicationLocale locale(
        base::i18n::GetKnownLanguageTag("ar-EG"));
    EXPECT_EQ(u"تم حظر النوافذ المنبثقة (١٬٢٣٤)", delegate->GetMessageText());
  }
}
