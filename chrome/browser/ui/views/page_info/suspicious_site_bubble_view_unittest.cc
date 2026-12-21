// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/page_info/suspicious_site_bubble_view.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/safe_browsing/suspicious_site_warnings/suspicious_site_controller_desktop.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_test_views_delegate.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#include "components/security_interstitials/core/unsafe_resource.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_helper.h"
#include "ui/views/test/views_test_utils.h"

namespace {

class ScopedWebContentsTestHelper {
 public:
  ScopedWebContentsTestHelper() {
    web_contents_ = factory_.CreateWebContents(&profile_);
  }

  ScopedWebContentsTestHelper(const ScopedWebContentsTestHelper&) = delete;
  ScopedWebContentsTestHelper& operator=(const ScopedWebContentsTestHelper&) =
      delete;

  TestingProfile* profile() { return &profile_; }
  content::WebContents* web_contents() { return web_contents_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  content::TestWebContentsFactory factory_;
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace

class SuspiciousSiteBubbleViewTest : public testing::Test {
 public:
  SuspiciousSiteBubbleViewTest() = default;

  SuspiciousSiteBubbleViewTest(const SuspiciousSiteBubbleViewTest&) = delete;
  SuspiciousSiteBubbleViewTest& operator=(const SuspiciousSiteBubbleViewTest&) =
      delete;

  void SetUp() override {
    sb_service_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingService>();
    test_ui_manager_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingUIManager>();
    sb_service_->SetUIManager(test_ui_manager_.get());
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(
        sb_service_.get());

    views::Widget::InitParams parent_params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    parent_params.context = views_helper_->GetContext();
    parent_window_ = std::make_unique<views::Widget>();
    parent_window_->Init(std::move(parent_params));

    content::WebContents* web_contents = web_contents_helper_.web_contents();
    content_settings::PageSpecificContentSettings::CreateForWebContents(
        web_contents,
        std::make_unique<PageSpecificContentSettingsDelegate>(web_contents));

    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents, GURL("https://suspicious.example.com"));

    bubble_ = static_cast<SuspiciousSiteBubbleView*>(
        CreateSuspiciousSiteBubbleForTesting(parent_window_->GetNativeView(),
                                             web_contents));
  }

  void TearDown() override {
    bubble_ = nullptr;
    if (parent_window_) {
      parent_window_->CloseNow();
    }
    parent_window_.reset();
    if (auto* web_contents = web_contents_helper_.web_contents()) {
      web_contents->RemoveUserData(
          safe_browsing::SuspiciousSiteControllerDesktop::UserDataKey());
    }
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
    sb_service_.reset();
    test_ui_manager_.reset();
  }

  void AttachCommittedControllerAndResetBubble(const GURL& url) {
    if (bubble_) {
      views::Widget* widget = bubble_->GetWidget();
      bubble_ = nullptr;
      widget->CloseNow();
    }
    content::WebContents* web_contents = web_contents_helper_.web_contents();
    auto nav =
        content::NavigationSimulator::CreateBrowserInitiated(url, web_contents);
    nav->Start();
    security_interstitials::UnsafeResource resource;
    resource.url = url;
    resource.threat_type =
        safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE;
    resource.threat_source = safe_browsing::ThreatSource::URL_REAL_TIME_CHECK;
    resource.is_async_check = true;
    resource.navigation_id = nav->GetNavigationHandle()->GetNavigationId();
    resource.rfh_locator =
        security_interstitials::UnsafeResourceLocator::CreateForFrameTreeNodeId(
            web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId().value());
    safe_browsing::SuspiciousSiteControllerDesktop::ShowForWebContents(
        web_contents, resource);
    nav->Commit();
    ASSERT_NE(safe_browsing::SuspiciousSiteControllerDesktop::FromWebContents(
                  web_contents),
              nullptr);
    bubble_ = static_cast<SuspiciousSiteBubbleView*>(
        CreateSuspiciousSiteBubbleForTesting(parent_window_->GetNativeView(),
                                             web_contents));
  }

 protected:
  ScopedWebContentsTestHelper web_contents_helper_;
  std::unique_ptr<views::ViewsTestHelper> views_helper_ =
      views::ViewsTestHelper::Create(
          std::make_unique<ChromeTestViewsDelegate<>>());
  scoped_refptr<safe_browsing::TestSafeBrowsingService> sb_service_;
  scoped_refptr<safe_browsing::TestSafeBrowsingUIManager> test_ui_manager_;

  raw_ptr<SuspiciousSiteBubbleView> bubble_ = nullptr;
  std::unique_ptr<views::Widget> parent_window_;
};

TEST_F(SuspiciousSiteBubbleViewTest, BubbleTypeAndElements) {
  EXPECT_EQ(PageInfoBubbleViewBase::GetShownBubbleTypeForTesting(
                web_contents_helper_.web_contents()),
            PageInfoBubbleViewBase::BUBBLE_SUSPICIOUS_SITE);
  EXPECT_NE(bubble_->back_to_safety_button_for_testing(), nullptr);
  EXPECT_NE(bubble_->mark_as_safe_button_for_testing(), nullptr);
  EXPECT_NE(bubble_->description_label_for_testing(), nullptr);
  const std::u16string expected_title =
      l10n_util::GetStringUTF16(IDS_SUSPICIOUS_SITE_TITLE);
  EXPECT_EQ(bubble_->GetWindowTitle(), expected_title);
  EXPECT_EQ(bubble_->GetAccessibleWindowTitle(), expected_title);
  EXPECT_EQ(bubble_->GetWidget()
                ->GetRootView()
                ->GetViewAccessibility()
                .GetCachedName(),
            expected_title);
  EXPECT_TRUE(
      web_contents_helper_.web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, WebContentsInputIgnoredWhileBubbleOpen) {
  EXPECT_TRUE(
      web_contents_helper_.web_contents()->ShouldIgnoreInputEventsForTesting());
  views::Widget* widget = bubble_->GetWidget();
  bubble_ = nullptr;
  widget->CloseNow();
  EXPECT_FALSE(
      web_contents_helper_.web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, MarkAsSafeAllowsHost) {
  HostContentSettingsMap* hcsm = HostContentSettingsMapFactory::GetForProfile(
      web_contents_helper_.profile());
  safe_browsing::SuspiciousSiteWarningAllowlist allowlist(hcsm);
  EXPECT_FALSE(allowlist.IsSiteAllowedForHost("suspicious.example.com"));

  views::test::ButtonTestApi(bubble_->mark_as_safe_button_for_testing())
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_TRUE(allowlist.IsSiteAllowedForHost("suspicious.example.com"));
  EXPECT_TRUE(bubble_->GetWidget()->IsClosed());
  EXPECT_FALSE(
      web_contents_helper_.web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, BackToSafetyClick) {
  views::test::ButtonTestApi(bubble_->back_to_safety_button_for_testing())
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_TRUE(bubble_->GetWidget()->IsClosed());
  EXPECT_EQ(web_contents_helper_.web_contents()->GetVisibleURL(),
            GURL(chrome::kChromeUINewTabURL));
  EXPECT_FALSE(
      web_contents_helper_.web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, DoesNotCloseOnSecurityStateChange) {
  content::WebContents* web_contents = web_contents_helper_.web_contents();
  ASSERT_FALSE(bubble_->GetWidget()->IsClosed());
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());

  // Direct security state change notification should not close the bubble.
  web_contents->DidChangeVisibleSecurityState();
  EXPECT_FALSE(bubble_->GetWidget()->IsClosed());
  EXPECT_EQ(PageInfoBubbleViewBase::GetShownBubbleTypeForTesting(web_contents),
            PageInfoBubbleViewBase::BUBBLE_SUSPICIOUS_SITE);
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());

  // Same-document navigation (which triggers DidChangeVisibleSecurityState)
  // should also keep the bubble open and input blocked.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://suspicious.example.com/#section"),
      web_contents->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_FALSE(bubble_->GetWidget()->IsClosed());
  EXPECT_EQ(PageInfoBubbleViewBase::GetShownBubbleTypeForTesting(web_contents),
            PageInfoBubbleViewBase::BUBBLE_SUSPICIOUS_SITE);
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());

  // Cross-document navigation in the primary main frame should close the
  // bubble and unblock input.
  views::Widget* widget = bubble_->GetWidget();
  bubble_ = nullptr;
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents, GURL("https://other.example.com"));
  EXPECT_TRUE(widget->IsClosed());
  widget->CloseNow();
  EXPECT_FALSE(web_contents->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, StaysOpenOnSameOriginBlobNavigation) {
  AttachCommittedControllerAndResetBubble(
      GURL("https://suspicious.example.com"));
  content::WebContents* web_contents = web_contents_helper_.web_contents();
  ASSERT_FALSE(bubble_->GetWidget()->IsClosed());
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("blob:https://suspicious.example.com/1234-5678"),
      web_contents->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_FALSE(bubble_->GetWidget()->IsClosed());
  EXPECT_EQ(PageInfoBubbleViewBase::GetShownBubbleTypeForTesting(web_contents),
            PageInfoBubbleViewBase::BUBBLE_SUSPICIOUS_SITE);
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, StaysOpenOnRendererInitiatedAboutBlank) {
  AttachCommittedControllerAndResetBubble(
      GURL("https://suspicious.example.com"));
  content::WebContents* web_contents = web_contents_helper_.web_contents();
  ASSERT_FALSE(bubble_->GetWidget()->IsClosed());
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("about:blank"), web_contents->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_FALSE(bubble_->GetWidget()->IsClosed());
  EXPECT_EQ(PageInfoBubbleViewBase::GetShownBubbleTypeForTesting(web_contents),
            PageInfoBubbleViewBase::BUBBLE_SUSPICIOUS_SITE);
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, ClosesOnCrossOriginBlobNavigation) {
  AttachCommittedControllerAndResetBubble(
      GURL("https://suspicious.example.com"));
  content::WebContents* web_contents = web_contents_helper_.web_contents();
  views::Widget* widget = bubble_->GetWidget();
  bubble_ = nullptr;

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("blob:https://other.example.com/1234-5678"),
      web_contents->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_TRUE(widget->IsClosed());
  widget->CloseNow();
  EXPECT_FALSE(web_contents->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest, ClosesOnBrowserInitiatedAboutBlank) {
  AttachCommittedControllerAndResetBubble(
      GURL("https://suspicious.example.com"));
  content::WebContents* web_contents = web_contents_helper_.web_contents();
  views::Widget* widget = bubble_->GetWidget();
  bubble_ = nullptr;

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents, GURL("about:blank"));

  EXPECT_TRUE(widget->IsClosed());
  widget->CloseNow();
  EXPECT_FALSE(web_contents->ShouldIgnoreInputEventsForTesting());
}

TEST_F(SuspiciousSiteBubbleViewTest,
       ClosesWhenControllerIsRemovedBeforeBlobNavigation) {
  AttachCommittedControllerAndResetBubble(
      GURL("https://suspicious.example.com"));
  content::WebContents* web_contents = web_contents_helper_.web_contents();
  web_contents->RemoveUserData(
      safe_browsing::SuspiciousSiteControllerDesktop::UserDataKey());

  views::Widget* widget = bubble_->GetWidget();
  bubble_ = nullptr;

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("blob:https://suspicious.example.com/1234-5678"),
      web_contents->GetPrimaryMainFrame())
      ->Commit();

  EXPECT_TRUE(widget->IsClosed());
  widget->CloseNow();
  EXPECT_FALSE(web_contents->ShouldIgnoreInputEventsForTesting());
}
