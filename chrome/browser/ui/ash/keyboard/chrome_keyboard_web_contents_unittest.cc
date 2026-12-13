// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/keyboard/chrome_keyboard_web_contents.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/ash/keyboard/chrome_keyboard_controller_client.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui.h"
#include "content/public/common/referrer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

class ChromeKeyboardWebContentsTest : public ChromeRenderViewHostTestHarness {
 public:
  ChromeKeyboardWebContentsTest() = default;
  ~ChromeKeyboardWebContentsTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    chrome_keyboard_controller_client_ =
        ChromeKeyboardControllerClient::CreateForTest();
  }

  void TearDown() override {
    chrome_keyboard_web_contents_.reset();
    chrome_keyboard_controller_client_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void CreateWebContents(const GURL& url,
                         ChromeKeyboardWebContents::LoadCallback callback) {
    chrome_keyboard_web_contents_ = std::make_unique<ChromeKeyboardWebContents>(
        profile(), url, std::move(callback), base::NullCallback());
  }

 protected:
  std::unique_ptr<ChromeKeyboardControllerClient>
      chrome_keyboard_controller_client_;
  std::unique_ptr<ChromeKeyboardWebContents> chrome_keyboard_web_contents_;
};

class TestDelegate : public content::WebContentsDelegate {
 public:
  explicit TestDelegate(content::WebContents* contents) {
    contents->SetDelegate(this);
  }
  ~TestDelegate() override = default;

  // content::WebContentsDelegate:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    opened_++;
    return source;
  }

  int opened() const { return opened_; }

 private:
  int opened_ = 0;
};

}  // namespace

// Calling SetKeyboardUrl with a different URL should open the new page.
TEST_F(ChromeKeyboardWebContentsTest, SetKeyboardUrl) {
  CreateWebContents(GURL("http://foo.com"), base::DoNothing());
  ASSERT_TRUE(chrome_keyboard_web_contents_->web_contents());

  // Override the delegate to test that OpenURLFromTab gets called.
  TestDelegate delegate(chrome_keyboard_web_contents_->web_contents());

  chrome_keyboard_web_contents_->SetKeyboardUrl(GURL("http://bar.com"));
  EXPECT_EQ(1, delegate.opened());
}

TEST_F(ChromeKeyboardWebContentsTest,
       BlocksRendererInitiatedMainFrameCrossProcessNavigation) {
  const GURL kInitialUrl("https://foo.com/");
  const GURL kCrossOriginUrl("https://bar.com/");
  CreateWebContents(kInitialUrl, base::DoNothing());
  content::WebContents* web_contents =
      chrome_keyboard_web_contents_->web_contents();
  ASSERT_TRUE(web_contents);

  content::WebContentsDelegate* delegate = web_contents->GetDelegate();
  ASSERT_TRUE(delegate);
  EXPECT_FALSE(delegate->ShouldAllowRendererInitiatedCrossProcessNavigation(
      /*is_outermost_main_frame_navigation=*/true));
  EXPECT_TRUE(delegate->ShouldAllowRendererInitiatedCrossProcessNavigation(
      /*is_outermost_main_frame_navigation=*/false));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents,
                                                             kInitialUrl);
  EXPECT_EQ(kInitialUrl, web_contents->GetLastCommittedURL());

  // Renderer-initiated cross-process navigation in the outermost main frame
  // should be canceled.
  auto main_frame_navigation =
      content::NavigationSimulator::CreateRendererInitiated(
          kCrossOriginUrl, web_contents->GetPrimaryMainFrame());
  main_frame_navigation->ReadyToCommit();
  EXPECT_TRUE(main_frame_navigation->HasFailed());
  EXPECT_EQ(kInitialUrl, web_contents->GetLastCommittedURL());

  // Renderer-initiated cross-process navigation in a subframe should still be
  // allowed.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  auto subframe_navigation =
      content::NavigationSimulator::CreateRendererInitiated(kCrossOriginUrl,
                                                            subframe);
  subframe_navigation->Commit();
  EXPECT_FALSE(subframe_navigation->HasFailed());
  EXPECT_EQ(
      kCrossOriginUrl,
      subframe_navigation->GetFinalRenderFrameHost()->GetLastCommittedURL());
}

TEST_F(ChromeKeyboardWebContentsTest,
       OpenURLFromTabRejectsRendererInitiatedAndNewTabDispositions) {
  const GURL kInitialUrl("https://foo.com/");
  const GURL kOtherUrl("https://bar.com/");
  CreateWebContents(kInitialUrl, base::DoNothing());
  content::WebContents* web_contents =
      chrome_keyboard_web_contents_->web_contents();
  ASSERT_TRUE(web_contents);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents,
                                                             kInitialUrl);
  ASSERT_EQ(kInitialUrl, web_contents->GetLastCommittedURL());

  // Renderer-initiated `OpenURL` requests should be rejected regardless of
  // disposition.
  content::OpenURLParams renderer_singleton_tab_params(
      kOtherUrl, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kSingletonTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  renderer_singleton_tab_params.initiator_origin =
      url::Origin::Create(kInitialUrl);
  EXPECT_EQ(nullptr, web_contents->OpenURL(renderer_singleton_tab_params,
                                           /*navigation_handle_callback=*/{}));
  EXPECT_EQ(nullptr, web_contents->GetController().GetPendingEntry());
  EXPECT_EQ(kInitialUrl, web_contents->GetVisibleURL());

  content::OpenURLParams renderer_new_tab_params(
      kOtherUrl, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  renderer_new_tab_params.initiator_origin = url::Origin::Create(kInitialUrl);
  EXPECT_EQ(nullptr, web_contents->OpenURL(renderer_new_tab_params,
                                           /*navigation_handle_callback=*/{}));
  EXPECT_EQ(nullptr, web_contents->GetController().GetPendingEntry());
  EXPECT_EQ(kInitialUrl, web_contents->GetVisibleURL());

  // Non-`kSingletonTab` dispositions should also be rejected even when
  // browser-initiated.
  content::OpenURLParams new_tab_params =
      content::OpenURLParams::CreateBrowserInitiated(
          kOtherUrl, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(nullptr, web_contents->OpenURL(new_tab_params,
                                           /*navigation_handle_callback=*/{}));
  EXPECT_EQ(nullptr, web_contents->GetController().GetPendingEntry());
  EXPECT_EQ(kInitialUrl, web_contents->GetVisibleURL());

  // Browser-initiated `kSingletonTab` loads (used by `LoadContents` /
  // `SetKeyboardUrl`) should succeed.
  content::OpenURLParams browser_singleton_params =
      content::OpenURLParams::CreateBrowserInitiated(
          kOtherUrl, ui::mojom::WindowOpenDisposition::kSingletonTab,
          ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  EXPECT_EQ(web_contents,
            web_contents->OpenURL(browser_singleton_params,
                                  /*navigation_handle_callback=*/{}));
  EXPECT_NE(nullptr, web_contents->GetController().GetPendingEntry());
  EXPECT_EQ(kOtherUrl, web_contents->GetVisibleURL());
}
