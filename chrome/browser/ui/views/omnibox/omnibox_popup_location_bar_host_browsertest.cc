// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host.h"

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/views/focus/focus_manager.h"

// With Omnibox_HostUnboundedInLocationBar enabled, LocationBarView builds
// OmniboxPopupViewFullWebUI with OmniboxPopupLocationBarHost (no popup
// presenter), and ShouldDrawFullPopupShadowInWebUI() is false even with
// kOmniboxFullWebUIShadow enabled.
class OmniboxPopupLocationBarHostBrowserTest : public InProcessBrowserTest {
 public:
  OmniboxPopupLocationBarHostBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{omnibox::internal::kWebUIOmniboxFullPopup,
          {{"Omnibox_HostUnboundedInLocationBar", "true"}}},
         {omnibox::internal::kWebUIOmniboxPopup, {}},
         {omnibox::kOmniboxFullWebUIShadow, {}}},
        {features::kWebUILocationBar, features::kWebUIToolbar});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostBrowserTest,
                       UsesLocationBarPopupHostWhenParamEnabled) {
  LocationBarView* location_bar =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar()
          ->location_bar_view();
  ASSERT_TRUE(location_bar);
  EXPECT_TRUE(omnibox::ShouldHostUnboundedOmniboxInLocationBar());
  EXPECT_FALSE(omnibox::ShouldDrawFullPopupShadowInWebUI());
  EXPECT_TRUE(location_bar->is_full_webui_omnibox());
  EXPECT_FALSE(location_bar->GetOmniboxPopupPresenterForTesting());
  OmniboxPopupView* popup_view = location_bar->GetOmniboxPopupView();
  ASSERT_TRUE(popup_view);
  EXPECT_TRUE(popup_view->popup_host());
}

// Tests moving the `WebContents` of the omnibox hosted in `LocationBarView`
// from one browser window's host to another's.
class OmniboxPopupLocationBarHostMoveBrowserTest
    : public OmniboxPopupLocationBarHostBrowserTest {
 public:
  OmniboxPopupLocationBarHostMoveBrowserTest() {
    share_feature_list_.InitAndEnableFeature(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows);
  }

 protected:
  static LocationBarView* GetLocationBar(BrowserWindowInterface* browser) {
    return BrowserView::GetBrowserViewForBrowser(browser)
        ->toolbar()
        ->location_bar_view();
  }

  // The fixture's features make every window's popup host an
  // `OmniboxPopupLocationBarHost`.
  static OmniboxPopupLocationBarHost* GetHost(BrowserWindowInterface* browser) {
    return static_cast<OmniboxPopupLocationBarHost*>(
        GetLocationBar(browser)->GetOmniboxPopupView()->popup_host());
  }

  static content::WebContents* GetPopupContents(
      BrowserWindowInterface* browser) {
    OmniboxPopupWebUIBaseContent* content = GetHost(browser)->GetWebUIContent();
    return content ? content->GetWrappedWebContents() : nullptr;
  }

  // Clears focus and stored focus on `browser` before hiding its host, so
  // asynchronous window-manager activation events cannot restore focus to
  // `LocationBarView` and re-show the host.
  static void ClearOmniboxFocusAndHide(BrowserWindowInterface* browser) {
    LocationBarView* location_bar = GetLocationBar(browser);
    if (views::FocusManager* focus_manager = location_bar->GetFocusManager()) {
      focus_manager->ClearFocus();
      focus_manager->SetStoredFocusView(nullptr);
    }
    location_bar->GetOmniboxController()->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kNone);
    GetHost(browser)->Hide();
  }

  // Returns the loaded `WebContents` of the first window's host once its
  // handlers are ready and the host is hidden and releasable.
  content::WebContents* WaitForIdlePopupContents() {
    content::WebContents* contents = GetPopupContents(browser());
    if (!contents || !content::WaitForLoadStop(contents)) {
      ADD_FAILURE() << "The omnibox page didn't load";
      return nullptr;
    }
    OmniboxPopupUI* popup_ui =
        contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return popup_ui->omnibox_handler() &&
             popup_ui->is_popup_handler_ready() &&
             GetLocationBar(browser())->IsFullWebUiOmniboxReady();
    }));
    ClearOmniboxFocusAndHide(browser());
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return GetHost(browser())->CanReleaseWebUIContents(); }));
    return contents;
  }

  // Opens a second window of the profile without letting the profile pool take
  // `browser()`'s popup on activation, and drops any page the second window's
  // host created.
  BrowserWindowInterface* CreateOtherBrowserWithoutPopupContents() {
    base::ScopedClosureRunner release_blocker =
        GetHost(browser())->BlockReleaseForTesting();
    BrowserWindowInterface* other_browser =
        CreateBrowser(browser()->GetProfile());
    ui_test_utils::WaitUntilBrowserBecomeActive(other_browser);
    // Drain the `TakeIdleWebUIContentsIfNeeded()` task posted by
    // `OnWidgetActivationChanged()` while `release_blocker` is still held.
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    ClearOmniboxFocusAndHide(other_browser);
    if (GetHost(other_browser)->GetWebUIContent()) {
      GetHost(other_browser)->ReleaseWebUIContents();
    }
    return other_browser;
  }

  static void MovePopup(BrowserWindowInterface* from,
                        BrowserWindowInterface* to) {
    GetHost(to)->AdoptWebUIContents(GetHost(from)->ReleaseWebUIContents());
  }

 private:
  base::test::ScopedFeatureList share_feature_list_;
};

// The page moves to the other window's host without loading a new one, and
// focusing the omnibox in the window that released it creates a new page while
// the other window's popup is pinned.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostMoveBrowserTest, MovesPopup) {
  content::WebContents* contents = WaitForIdlePopupContents();
  ASSERT_TRUE(contents);
  BrowserWindowInterface* other_browser =
      CreateOtherBrowserWithoutPopupContents();
  ASSERT_TRUE(other_browser);
  EXPECT_FALSE(GetHost(other_browser)->GetWebUIContent());
  ASSERT_TRUE(GetHost(browser())->CanReleaseWebUIContents());

  MovePopup(browser(), other_browser);

  EXPECT_FALSE(GetHost(browser())->GetWebUIContent());
  EXPECT_FALSE(GetHost(browser())->CanReleaseWebUIContents());
  EXPECT_EQ(GetPopupContents(other_browser), contents);
  OmniboxPopupWebUIBaseContent* adopted_content =
      GetHost(other_browser)->GetWebUIContent();
  EXPECT_EQ(adopted_content->parent(), GetLocationBar(other_browser));
  EXPECT_FALSE(GetHost(other_browser)->IsShown());

  base::ScopedClosureRunner release_blocker =
      GetHost(other_browser)->BlockReleaseForTesting();
  GetLocationBar(browser())->OnOmniboxFocused();
  content::WebContents* new_contents = GetPopupContents(browser());
  ASSERT_TRUE(new_contents);
  EXPECT_NE(new_contents, contents);
}

// A shown host or one with a release blocker keeps its page.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostMoveBrowserTest,
                       ShownOrBlockedHostCannotReleasePopup) {
  ASSERT_TRUE(WaitForIdlePopupContents());
  ASSERT_TRUE(GetHost(browser())->CanReleaseWebUIContents());

  {
    base::ScopedClosureRunner release_blocker =
        GetHost(browser())->BlockReleaseForTesting();
    EXPECT_FALSE(GetHost(browser())->CanReleaseWebUIContents());
  }
  EXPECT_TRUE(GetHost(browser())->CanReleaseWebUIContents());

  GetHost(browser())->Show();
  EXPECT_FALSE(GetHost(browser())->CanReleaseWebUIContents());

  GetHost(browser())->Hide();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetHost(browser())->CanReleaseWebUIContents(); }));
}

// Adopting a loaded page routes focus in the new window to WebUI once the page
// replies to `BindWindowSession()`, and releasing it lets the old window's
// native omnibox take focus again.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostMoveBrowserTest,
                       MovingPopupMovesWebUIFocus) {
  ASSERT_TRUE(WaitForIdlePopupContents());
  BrowserWindowInterface* other_browser =
      CreateOtherBrowserWithoutPopupContents();
  ASSERT_TRUE(other_browser);
  LocationBarView* other_location_bar = GetLocationBar(other_browser);
  EXPECT_FALSE(other_location_bar->IsFullWebUiOmniboxReady());
  EXPECT_FALSE(other_location_bar->IsFocusable());
  EXPECT_TRUE(other_location_bar->omnibox_view()->IsFocusable());
  ASSERT_TRUE(GetHost(browser())->CanReleaseWebUIContents());

  MovePopup(browser(), other_browser);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return other_location_bar->IsFullWebUiOmniboxReady(); }));
  EXPECT_TRUE(other_location_bar->IsFocusable());
  EXPECT_FALSE(other_location_bar->omnibox_view()->IsFocusable());
  LocationBarView* location_bar = GetLocationBar(browser());
  EXPECT_FALSE(location_bar->IsFullWebUiOmniboxReady());
  EXPECT_FALSE(location_bar->IsFocusable());
  EXPECT_TRUE(location_bar->omnibox_view()->IsFocusable());
}

// Once `content_` is released, a delayed `StoreLocationBarForReactivation()`
// does not match a null stored focus view against the null `content_` pointer
// and move or store focus on `LocationBarView`.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostMoveBrowserTest,
                       StoreLocationBarForReactivationIsNoOpAfterRelease) {
  ASSERT_TRUE(WaitForIdlePopupContents());
  views::FocusManager* focus_manager =
      GetLocationBar(browser())->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  OmniboxPopupWebUIBaseContent* content = GetHost(browser())->GetWebUIContent();
  ASSERT_TRUE(content);
  focus_manager->SetStoredFocusView(content);
  ASSERT_EQ(focus_manager->GetStoredFocusView(), content);

  GetHost(browser())->ReleaseWebUIContents();
  focus_manager->ClearFocus();
  ASSERT_EQ(focus_manager->GetFocusedView(), nullptr);
  ASSERT_EQ(focus_manager->GetStoredFocusView(), nullptr);

  GetHost(browser())->StoreLocationBarForReactivationForTesting();
  EXPECT_EQ(focus_manager->GetFocusedView(), nullptr);
  EXPECT_EQ(focus_manager->GetStoredFocusView(), nullptr);
}

// With Omnibox_HostUnboundedInLocationBar off, the Full WebUI popup uses its
// popup widget presenter, and ShouldDrawFullPopupShadowInWebUI() follows
// kOmniboxFullWebUIShadow.
class OmniboxPopupLocationBarHostParamOffBrowserTest
    : public InProcessBrowserTest {
 public:
  OmniboxPopupLocationBarHostParamOffBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{omnibox::internal::kWebUIOmniboxFullPopup,
          {{"Omnibox_HostUnboundedInLocationBar", "false"}}},
         {omnibox::internal::kWebUIOmniboxPopup, {}},
         {omnibox::kOmniboxFullWebUIShadow, {}}},
        {features::kWebUILocationBar, features::kWebUIToolbar});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostParamOffBrowserTest,
                       UsesPopupPresenterWhenParamDisabled) {
  LocationBarView* location_bar =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar()
          ->location_bar_view();
  ASSERT_TRUE(location_bar);
  EXPECT_FALSE(omnibox::ShouldHostUnboundedOmniboxInLocationBar());
  EXPECT_TRUE(omnibox::ShouldDrawFullPopupShadowInWebUI());
  EXPECT_TRUE(location_bar->is_full_webui_omnibox());
  OmniboxPopupPresenterBase* presenter =
      location_bar->GetOmniboxPopupPresenterForTesting();
  ASSERT_TRUE(presenter);
  EXPECT_EQ(presenter, location_bar->GetOmniboxPopupView()->popup_host());
}
