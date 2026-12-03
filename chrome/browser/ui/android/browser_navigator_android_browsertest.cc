// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/navigator/browser_navigator.h"

#include <optional>
#include <tuple>

#include "base/base_switches.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/android_buildflags.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/test/android/browser_window_android_browsertest_base.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/browser_created_waiter.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/feed/feed_feature_list.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_types.h"

namespace {

// Helper classes used to track tabs and navigations.
class NavigationCounter : public content::WebContentsObserver {
 public:
  explicit NavigationCounter(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    // Ignore warmup navigation.
    if (base::EndsWith(handle->GetURL().path(), "warmup.html")) {
      return;
    }
    finish_count_++;
  }

  int finish_count() const { return finish_count_; }

 private:
  int finish_count_ = 0;
};

class TabAdditionObserver : public TabListInterfaceObserver {
 public:
  void OnTabAdded(TabListInterface& tab_list,
                  tabs::TabInterface* tab,
                  int index) override {
    counter_ = std::make_unique<NavigationCounter>(tab->GetContents());
  }

  NavigationCounter* counter() { return counter_.get(); }

 private:
  std::unique_ptr<NavigationCounter> counter_;
};

class NavigationUIDataObserver : public content::WebContentsObserver {
 public:
  explicit NavigationUIDataObserver(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    last_navigation_ui_data_ = handle->GetNavigationUIData();
    if (last_navigation_ui_data_) {
      last_bookmark_id_ =
          static_cast<ChromeNavigationUIData*>(last_navigation_ui_data_.get())
              ->bookmark_id();
    }
  }

  content::NavigationUIData* last_navigation_ui_data() {
    return last_navigation_ui_data_;
  }

  std::optional<int64_t> last_bookmark_id() { return last_bookmark_id_; }

 private:
  raw_ptr<content::NavigationUIData> last_navigation_ui_data_ = nullptr;
  std::optional<int64_t> last_bookmark_id_;
};

}  // namespace

class NavigateAndroidBrowserTest : public BrowserWindowAndroidBrowserTestBase {
 public:
  void SetUpOnMainThread() override {
    BrowserWindowAndroidBrowserTestBase::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    std::vector<BrowserWindowInterface*> windows =
        GetAllBrowserWindowInterfaces();
    ASSERT_EQ(1u, windows.size());
    browser_window_ = windows[0];

    tab_list_ = TabListInterface::From(browser_window_);
    ASSERT_EQ(1, tab_list_->GetTabCount());

    web_contents_ = tab_list_->GetActiveTab()->GetContents();
    ASSERT_TRUE(web_contents_);
  }

 protected:
  GURL StartAtURL(const std::string& url_path) {
    const GURL url = embedded_test_server()->GetURL(url_path);
    CHECK(content::NavigateToURL(web_contents_, url));
    CHECK_EQ(url, web_contents_->GetLastCommittedURL());
    return url;
  }

  // Helper to add tabs to the current window.
  void CreateTabs(int count) {
    for (int i = 0; i < count; ++i) {
      NavigateParams params(browser_window_, GURL("about:blank"),
                            ui::PAGE_TRANSITION_TYPED);
      params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
      Navigate(&params);
    }
  }

  void SetTabToNewTabPageWithNoHistory() {
    content::NavigationController::LoadURLParams params{
        chrome::ChromeUINewTabURLAsGURL()};
    params.should_replace_current_entry = true;
    web_contents_->GetController().LoadURLWithParams(params);
    content::TestNavigationObserver observer(web_contents_);
    observer.Wait();
  }

  void CloseAllTabs() {
    while (tab_list_->GetTabCount() > 0) {
      tab_list_->CloseTab(tab_list_->GetTab(0)->GetHandle());
    }
  }

  BrowserWindowInterface* CreateIncognitoBrowserWindow() {
    Profile* incognito_profile =
        GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
    BrowserWindowCreateParams create_params(BrowserWindowInterface::TYPE_NORMAL,
                                            *incognito_profile, false);
    base::test::TestFuture<BrowserWindowInterface*> future;
    CreateBrowserWindow(std::move(create_params), future.GetCallback());
    BrowserWindowInterface* incognito_window = future.Get();
    EXPECT_TRUE(incognito_window);
    EXPECT_TRUE(incognito_window->GetProfile()->IsOffTheRecord());
    return incognito_window;
  }

  BrowserWindowInterface* CreateNormalBrowserWindow() {
    Profile* profile = GetProfile();
    BrowserWindowCreateParams create_params(BrowserWindowInterface::TYPE_NORMAL,
                                            *profile, false);
    base::test::TestFuture<BrowserWindowInterface*> future;
    CreateBrowserWindow(std::move(create_params), future.GetCallback());
    BrowserWindowInterface* new_window = future.Get();
    EXPECT_TRUE(new_window);
    EXPECT_FALSE(new_window->GetProfile()->IsOffTheRecord());
    return new_window;
  }

  BrowserWindowInterface* CreatePopupBrowserWindow(Profile* profile = nullptr) {
    if (!profile) {
      profile = GetProfile();
    }
    BrowserWindowCreateParams create_params(BrowserWindowInterface::TYPE_POPUP,
                                            *profile, false);
    base::test::TestFuture<BrowserWindowInterface*> future;
    CreateBrowserWindow(std::move(create_params), future.GetCallback());
    BrowserWindowInterface* popup_window = future.Get();
    EXPECT_TRUE(popup_window);
    EXPECT_EQ(popup_window->GetType(), BrowserWindowInterface::TYPE_POPUP);
    return popup_window;
  }

  std::unique_ptr<content::WebContents> CreateWebContents() {
    content::WebContents::CreateParams create_params(GetProfile());
    return content::WebContents::Create(create_params);
  }

  raw_ptr<BrowserWindowInterface> browser_window_;
  raw_ptr<TabListInterface> tab_list_;
  raw_ptr<content::WebContents> web_contents_;
};

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, Disposition_CurrentTab) {
  const GURL url1 = StartAtURL("/title1.html");

  // Prepare and execute a CURRENT_TAB navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = web_contents_;

  content::TestNavigationObserver navigation_observer(web_contents_);
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  EXPECT_TRUE(handle);
  EXPECT_EQ(url2, handle->GetURL());
  navigation_observer.Wait();

  // Verify the navigation happened in the same tab and window.
  EXPECT_EQ(params.browser, browser_window_);
  EXPECT_EQ(url2, web_contents_->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetTabCount());
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_NewBackgroundTab) {
  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0 (active), Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Set the middle tab (Index 1) as active to test insertion logic.
  // Current state: [Tab0, Tab1 (Active), Tab2]
  tabs::TabInterface* source_tab = tab_list_->GetTab(1);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(1, tab_list_->GetActiveIndex());

  // 1. Prepare and execute first NEW_BACKGROUND_TAB navigation.
  // With PAGE_TRANSITION_LINK, the new tab should be inserted next to the
  // opener.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params1(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params1.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params1.source_contents = source_tab->GetContents();

  base::WeakPtr<content::NavigationHandle> handle1 = Navigate(&params1);
  ASSERT_TRUE(handle1);
  content::TestNavigationObserver observer1(handle1->GetWebContents());
  observer1.Wait();

  // Verify state: [Tab0, Tab1 (Active), NewTab1, Tab2]
  EXPECT_EQ(4, tab_list_->GetTabCount());
  tabs::TabInterface* new_tab1 = tab_list_->GetTab(2);
  EXPECT_EQ(url2, new_tab1->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(content::Visibility::HIDDEN,
            new_tab1->GetContents()->GetVisibility());
  EXPECT_EQ(source_tab, tab_list_->GetActiveTab());

  // 2. Prepare and execute second NEW_BACKGROUND_TAB navigation from SAME
  // opener. It should be inserted AFTER NewTab1 but BEFORE Tab2.
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  NavigateParams params2(browser_window_, url3, ui::PAGE_TRANSITION_LINK);
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params2.source_contents = source_tab->GetContents();

  base::WeakPtr<content::NavigationHandle> handle2 = Navigate(&params2);
  ASSERT_TRUE(handle2);
  content::TestNavigationObserver observer2(handle2->GetWebContents());
  observer2.Wait();

  // Verify State: [Tab0, Tab1 (Active), NewTab1, NewTab2, Tab2]
  EXPECT_EQ(5, tab_list_->GetTabCount());

  // Verify NewTab1 is still at Index 2
  EXPECT_EQ(new_tab1, tab_list_->GetTab(2));

  // Verify NewTab2 is at Index 3 (The key check)
  tabs::TabInterface* new_tab2 = tab_list_->GetTab(3);
  ASSERT_TRUE(new_tab2);
  EXPECT_EQ(url3, new_tab2->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(content::Visibility::HIDDEN,
            new_tab2->GetContents()->GetVisibility());

  // Verify original Tab2 pushed to Index 4
  EXPECT_EQ(GURL("about:blank"),
            tab_list_->GetTab(4)->GetContents()->GetVisibleURL());

  // Verify Active Tab is still Source Tab
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_NewBackgroundTab_InitiallyHidden) {
  StartAtURL("/title1.html");
  tabs::TabInterface* initial_tab = tab_list_->GetActiveTab();
  ASSERT_TRUE(initial_tab);

  const GURL background_url = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, background_url,
                        ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params.source_contents = initial_tab->GetContents();
  params.tabstrip_index = 1;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::WebContents* bg_contents = handle->GetWebContents();
  ASSERT_TRUE(bg_contents);
  content::TestNavigationObserver observer(bg_contents);
  observer.Wait();

  ASSERT_EQ(2, tab_list_->GetTabCount());
  EXPECT_EQ(0, tab_list_->GetActiveIndex());

  TabAndroid* bg_tab_android = TabAndroid::FromWebContents(bg_contents);
  ASSERT_TRUE(bg_tab_android);
  EXPECT_TRUE(bg_tab_android->IsHidden());
  EXPECT_EQ(content::Visibility::HIDDEN, bg_contents->GetVisibility());
  EXPECT_EQ("hidden", content::EvalJs(bg_contents, "document.visibilityState"));

  // Activating the background tab transitions WebContents to VISIBLE.
  tabs::TabInterface* bg_tab = tab_list_->GetTab(1);
  ASSERT_TRUE(bg_tab);
  tab_list_->ActivateTab(bg_tab->GetHandle());
  EXPECT_FALSE(bg_tab_android->IsHidden());
  EXPECT_EQ(content::Visibility::VISIBLE, bg_contents->GetVisibility());
  EXPECT_EQ("visible",
            content::EvalJs(bg_contents, "document.visibilityState"));

  // Switching back transitions WebContents back to HIDDEN.
  tab_list_->ActivateTab(initial_tab->GetHandle());
  EXPECT_TRUE(bg_tab_android->IsHidden());
  EXPECT_EQ(content::Visibility::HIDDEN, bg_contents->GetVisibility());
  EXPECT_EQ("hidden", content::EvalJs(bg_contents, "document.visibilityState"));
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_NewBackgroundTab_NotLink_AppendsToEnd) {
  // Test ensuring that background navigations that are NOT links (e.g. Typed,
  // Bookmarks) are appended to the end of the tabstrip, rather than grouped
  // next to the opener.
  // This verifies usage of TabLaunchType::FROM_BROWSER_ACTIONS (or similar)
  // instead of FROM_LONGPRESS_BACKGROUND.

  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0 (active), Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Set the middle tab (Index 1) as active.
  tabs::TabInterface* source_tab = tab_list_->GetTab(1);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(1, tab_list_->GetActiveIndex());

  // Execute NEW_BACKGROUND_TAB navigation with PAGE_TRANSITION_TYPED.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params.source_contents = source_tab->GetContents();

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Expected State: [Tab0, Tab1 (Active), Tab2, NewTab]
  // The new tab should be at Index 3 (End), NOT Index 2 (Next to Opener).
  EXPECT_EQ(4, tab_list_->GetTabCount());

  tabs::TabInterface* new_tab = tab_list_->GetTab(3);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());

  // Verify active tab didn't change
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_NewForegroundTab) {
  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0 (active), Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Set the middle tab (Index 1) as active to test insertion logic.
  // Current state: [Tab0, Tab1 (Active), Tab2]
  tabs::TabInterface* source_tab = tab_list_->GetTab(1);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(1, tab_list_->GetActiveIndex());

  // Prepare and execute a NEW_FOREGROUND_TAB navigation from the active tab.
  // With PAGE_TRANSITION_LINK, the new tab should be inserted next to the
  // opener.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.source_contents = source_tab->GetContents();

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Observe the navigation in the new tab's WebContents.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify a new tab was created.
  EXPECT_EQ(4, tab_list_->GetTabCount());

  // Verify insertion position: Should be at Index 2 (right after active tab 1).
  // Expected State: [Tab0, Tab1, NewTab (Active), Tab2]
  tabs::TabInterface* new_tab = tab_list_->GetTab(2);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the new tab is now the active one.
  EXPECT_EQ(2, tab_list_->GetActiveIndex());
  EXPECT_EQ(new_tab, tab_list_->GetActiveTab());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_NewForegroundTab_Omnibox_AppendsToEnd) {
  // Test ensuring that foreground navigations from the Omnibox (TYPED)
  // are appended to the end of the tabstrip, rather than adjacent to the
  // opener.
  // This verifies usage of TabLaunchType::FROM_OMNIBOX.

  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0 (active), Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Set the middle tab (Index 1) as active.
  tabs::TabInterface* source_tab = tab_list_->GetTab(1);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(1, tab_list_->GetActiveIndex());

  // Execute NEW_FOREGROUND_TAB navigation with PAGE_TRANSITION_TYPED.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.source_contents = source_tab->GetContents();

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Expected State: [Tab0, Tab1, Tab2, NewTab (Active)]
  // The new tab should be at Index 3 (End), NOT Index 2 (Next to Opener).
  EXPECT_EQ(4, tab_list_->GetTabCount());

  tabs::TabInterface* new_tab = tab_list_->GetTab(3);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());

  // Verify new tab is active
  EXPECT_EQ(3, tab_list_->GetActiveIndex());
  EXPECT_EQ(new_tab, tab_list_->GetActiveTab());
}

// TODO(crbug.com/593154238): Flaky on Desktop Android devices.
#if BUILDFLAG(IS_DESKTOP_ANDROID)
#define MAYBE_Disposition_EmptyTabList_NewBackgroundTab \
  DISABLED_Disposition_EmptyTabList_NewBackgroundTab
#else
#define MAYBE_Disposition_EmptyTabList_NewBackgroundTab \
  Disposition_EmptyTabList_NewBackgroundTab
#endif
IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       MAYBE_Disposition_EmptyTabList_NewBackgroundTab) {
  CloseAllTabs();
  ASSERT_EQ(0, tab_list_->GetTabCount());

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Wait for the navigation to finish.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify disposition was coerced.
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);

  // Verify a new tab was created and became active.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_EmptyTabList_CurrentTab) {
  CloseAllTabs();
  ASSERT_EQ(0, tab_list_->GetTabCount());

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = nullptr;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Wait for the navigation to finish.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify disposition was coerced.
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);

  // Verify a new tab was created and became active.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

// TODO(crbug.com/527174183): Enable this after fixing flakiness.
IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    DISABLED_Navigate_FromEmptyPopup_PopulatesPopup_Foreground) {
  BrowserWindowInterface* popup_window = CreatePopupBrowserWindow();
  TabListInterface* popup_tab_list = TabListInterface::From(popup_window);

  // Close the initial tab to make the popup empty.
  while (popup_tab_list->GetTabCount() > 0) {
    popup_tab_list->CloseTab(popup_tab_list->GetTab(0)->GetHandle());
  }
  ASSERT_EQ(0, popup_tab_list->GetTabCount());

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(popup_window, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify navigation stayed in the popup window.
  EXPECT_EQ(params.browser, popup_window);
  EXPECT_EQ(1, popup_tab_list->GetTabCount());
  EXPECT_EQ(url,
            popup_tab_list->GetTab(0)->GetContents()->GetLastCommittedURL());
}

// TODO(crbug.com/527174183): Enable this after fixing flakiness.
IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    DISABLED_Navigate_FromEmptyPopup_PopulatesPopup_Background) {
  BrowserWindowInterface* popup_window = CreatePopupBrowserWindow();
  TabListInterface* popup_tab_list = TabListInterface::From(popup_window);

  // Close the initial tab to make the popup empty.
  while (popup_tab_list->GetTabCount() > 0) {
    popup_tab_list->CloseTab(popup_tab_list->GetTab(0)->GetHandle());
  }
  ASSERT_EQ(0, popup_tab_list->GetTabCount());

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(popup_window, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify navigation stayed in the popup window and disposition upgraded.
  EXPECT_EQ(params.browser, popup_window);
  EXPECT_EQ(params.disposition,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(1, popup_tab_list->GetTabCount());
  EXPECT_EQ(url,
            popup_tab_list->GetTab(0)->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, Navigate_ProfileShutdown) {
  const GURL url1 = StartAtURL("/title1.html");

  // Start shutdown on the profile.
  Profile* profile = browser_window_->GetProfile();
  profile->NotifyWillBeDestroyed();
  ASSERT_TRUE(profile->ShutdownStarted());

  // Prepare and execute a navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = web_contents_;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);

  // Verify the navigation was blocked.
  EXPECT_FALSE(handle);
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetTabCount());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_CurrentTab) {
  const GURL url1 = StartAtURL("/title1.html");

  // Prepare and execute a CURRENT_TAB navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = web_contents_;

  content::TestNavigationObserver navigation_observer(web_contents_);
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  EXPECT_TRUE(handle);
  EXPECT_EQ(url2, handle->GetURL());
  navigation_observer.Wait();

  // Verify the navigation happened in the same tab and window.
  EXPECT_EQ(params.browser, browser_window_);
  EXPECT_EQ(url2, web_contents_->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetTabCount());
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_NewBackgroundTab) {
  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0 (active), Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Set the middle tab (Index 1) as active.
  tabs::TabInterface* source_tab = tab_list_->GetTab(1);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(1, tab_list_->GetActiveIndex());

  // 1. First Background Tab
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params1(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params1.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params1.source_contents = source_tab->GetContents();

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future1;
  Navigate(&params1, future1.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle1 = future1.Get();
  ASSERT_TRUE(handle1);
  content::TestNavigationObserver observer1(handle1->GetWebContents());
  observer1.Wait();

  EXPECT_EQ(4, tab_list_->GetTabCount());
  tabs::TabInterface* new_tab1 = tab_list_->GetTab(2);
  EXPECT_EQ(url2, new_tab1->GetContents()->GetLastCommittedURL());

  // 2. Second Background Tab (Same Source)
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  NavigateParams params2(browser_window_, url3, ui::PAGE_TRANSITION_LINK);
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params2.source_contents = source_tab->GetContents();

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future2;
  Navigate(&params2, future2.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle2 = future2.Get();
  ASSERT_TRUE(handle2);
  content::TestNavigationObserver observer2(handle2->GetWebContents());
  observer2.Wait();

  // Verify Order: [Tab0, Tab1 (Active), NewTab1, NewTab2, Tab2]
  EXPECT_EQ(5, tab_list_->GetTabCount());

  // Verify NewTab1 still at Index 2
  EXPECT_EQ(new_tab1, tab_list_->GetTab(2));

  // Verify NewTab2 at Index 3
  EXPECT_EQ(url3, tab_list_->GetTab(3)->GetContents()->GetLastCommittedURL());

  // Verify Tab2 pushed to Index 4
  EXPECT_EQ(GURL("about:blank"),
            tab_list_->GetTab(4)->GetContents()->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_NewForegroundTab) {
  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0 (active), Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Set the middle tab (Index 1) as active to test insertion logic.
  // Current state: [Tab0, Tab1 (Active), Tab2]
  tabs::TabInterface* source_tab = tab_list_->GetTab(1);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(1, tab_list_->GetActiveIndex());

  // Prepare and execute a NEW_FOREGROUND_TAB navigation from the active tab.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.source_contents = source_tab->GetContents();

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Observe the navigation in the new tab's WebContents.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify a new tab was created.
  EXPECT_EQ(4, tab_list_->GetTabCount());

  // Verify insertion position: Should be at Index 2 (right after active tab 1).
  // Expected State: [Tab0, Tab1, NewTab (Active), Tab2]
  tabs::TabInterface* new_tab = tab_list_->GetTab(2);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the new tab is now the active one.
  EXPECT_EQ(2, tab_list_->GetActiveIndex());
  EXPECT_EQ(new_tab, tab_list_->GetActiveTab());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_EmptyTabList_NewBackgroundTab) {
  CloseAllTabs();
  ASSERT_EQ(0, tab_list_->GetTabCount());

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Wait for the navigation to finish.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify disposition was coerced.
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);

  // Verify a new tab was created and became active.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_EmptyTabList_CurrentTab) {
  CloseAllTabs();
  ASSERT_EQ(0, tab_list_->GetTabCount());

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = nullptr;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Wait for the navigation to finish.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify disposition was coerced.
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);

  // Verify a new tab was created and became active.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_CurrentTab_TabsClosedBeforeCallback) {
  StartAtURL("/title1.html");

  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = nullptr;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());

  // Close all tabs after Navigate() has queued the async navigation task,
  // before GetTabAndPerformNavigationAsync() executes.
  CloseAllTabs();
  ASSERT_EQ(0, tab_list_->GetTabCount());

  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  EXPECT_FALSE(handle);
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Navigate_ProfileShutdown) {
  const GURL url1 = StartAtURL("/title1.html");

  // Start shutdown on the profile.
  Profile* profile = browser_window_->GetProfile();
  profile->NotifyWillBeDestroyed();
  ASSERT_TRUE(profile->ShutdownStarted());

  // Prepare and execute a navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = web_contents_;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();

  // Verify the navigation was blocked.
  EXPECT_FALSE(handle);
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetTabCount());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_NewWindow) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Prepare and execute a NEW_WINDOW navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());

  // The new tab starts loading before the new window is ready, so the page may
  // finish loading before the callback runs.
  content::WebContents* new_contents = params.navigated_or_inserted_contents;
  ASSERT_TRUE(new_contents);
  content::TestNavigationObserver navigation_observer(new_contents);
  ASSERT_TRUE(future.Wait());
  navigation_observer.Wait();

  // Verify a new window was created and the navigation occurred in it.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());
  BrowserWindowInterface* new_window =
      windows[0] == browser_window_ ? windows[1] : windows[0];
  TabListInterface* new_tab_list = TabListInterface::From(new_window);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = new_tab_list->GetTab(0);
  ASSERT_TRUE(new_tab);
  EXPECT_NE(params.browser, browser_window_);
  EXPECT_EQ(params.browser, new_window);
  EXPECT_EQ(new_contents, new_tab->GetContents());
  EXPECT_EQ(url2, new_contents->GetLastCommittedURL());
  // The new window's tab is created for the navigation, so there is no initial
  // NTP to go back to.
  EXPECT_FALSE(new_contents->GetController().CanGoBack());

  // Verify the original window is unchanged.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, Async_Disposition_NewPopup) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Prepare and execute a NEW_POPUP navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());

  // The new tab starts loading before the new window is ready, so the page may
  // finish loading before the callback runs.
  content::WebContents* new_contents = params.navigated_or_inserted_contents;
  ASSERT_TRUE(new_contents);
  content::TestNavigationObserver navigation_observer(new_contents);
  ASSERT_TRUE(future.Wait());
  navigation_observer.Wait();

  // Verify a new window was created and the navigation occurred in it.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());
  BrowserWindowInterface* new_window =
      windows[0] == browser_window_ ? windows[1] : windows[0];
  EXPECT_NE(params.browser, browser_window_);
  EXPECT_EQ(params.browser, new_window);
  EXPECT_EQ(new_window->GetType(), BrowserWindowInterface::Type::TYPE_POPUP);
  TabListInterface* new_tab_list = TabListInterface::From(new_window);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = new_tab_list->GetTab(0);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the original window is unchanged.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_NewPopup_WithFeatures) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Prepare and execute a NEW_POPUP navigation with bounds.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.window_features.bounds = gfx::Rect(10, 20, 300, 400);

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());

  // The new tab starts loading before the new window is ready, so the page may
  // finish loading before the callback runs.
  content::WebContents* new_contents = params.navigated_or_inserted_contents;
  ASSERT_TRUE(new_contents);
  content::TestNavigationObserver navigation_observer(new_contents);
  ASSERT_TRUE(future.Wait());
  navigation_observer.Wait();

  // Verify a new window was created and the navigation occurred in it.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());
  BrowserWindowInterface* new_window =
      windows[0] == browser_window_ ? windows[1] : windows[0];
  EXPECT_NE(params.browser, browser_window_);
  EXPECT_EQ(params.browser, new_window);
  EXPECT_EQ(new_window->GetType(), BrowserWindowInterface::Type::TYPE_POPUP);

  // Verify bounds. Requested bounds are only applied when the window can be
  // resized (e.g. the SDK supports the window bounds API and the window is in
  // desktop windowing mode). Allow a margin of error for the rounding during
  // dip->px conversion.
  ui::WindowResizePrecheckResult resize_precheck_result;
  if (new_window->GetWindow()->CanResize(resize_precheck_result)) {
    constexpr int kBoundsToleranceDip = 2;
    const gfx::Rect expected_bounds(10, 20, 300, 400);
    const gfx::Rect actual_bounds = new_window->GetWindow()->GetBounds();
    EXPECT_NEAR(actual_bounds.x(), expected_bounds.x(), kBoundsToleranceDip);
    EXPECT_NEAR(actual_bounds.y(), expected_bounds.y(), kBoundsToleranceDip);
    EXPECT_NEAR(actual_bounds.right(), expected_bounds.right(),
                kBoundsToleranceDip);
    EXPECT_NEAR(actual_bounds.bottom(), expected_bounds.bottom(),
                kBoundsToleranceDip);
  }

  TabListInterface* new_tab_list = TabListInterface::From(new_window);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = new_tab_list->GetTab(0);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the original window is unchanged.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_NewPopup_ReturnsNull) {
  // Prepare and execute a NEW_POPUP navigation.
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;

  // Synchronous Navigate() should return null for NEW_POPUP.
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  EXPECT_FALSE(handle);
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    Disposition_OffTheRecord_FromRegularProfile_ReturnsNull) {
  ASSERT_FALSE(browser_window_->GetProfile()->IsOffTheRecord());

  // Prepare and execute an OFF_THE_RECORD navigation.
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;

  // Synchronous Navigate() from a regular profile should return null.
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  EXPECT_FALSE(handle);
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_OffTheRecord_FromIncognitoProfile) {
  // Create a new incognito window.
  BrowserWindowInterface* incognito_window = CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_window);
  ASSERT_EQ(1, incognito_tab_list->GetTabCount());

  // Prepare and execute an OFF_THE_RECORD navigation from the incognito window.
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(incognito_window, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Observe the navigation in the new tab's WebContents.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify a new tab was created in the incognito window and the navigation
  // occurred in it.
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);
  EXPECT_EQ(2, incognito_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = incognito_tab_list->GetTab(1);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the new tab is now the active one.
  EXPECT_EQ(1, incognito_tab_list->GetActiveIndex());
  EXPECT_EQ(new_tab, incognito_tab_list->GetActiveTab());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_OffTheRecord_FromRegularProfile) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());
  ASSERT_FALSE(browser_window_->GetProfile()->IsOffTheRecord());

  // Prepare and execute an OFF_THE_RECORD navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());

  // The new tab starts loading before the new window is ready, so the page may
  // finish loading before the callback runs.
  content::WebContents* new_contents = params.navigated_or_inserted_contents;
  ASSERT_TRUE(new_contents);
  content::TestNavigationObserver navigation_observer(new_contents);
  ASSERT_TRUE(future.Wait());
  navigation_observer.Wait();

  // Verify a new incognito window was created and the navigation occurred in
  // it.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());
  BrowserWindowInterface* new_window =
      windows[0] == browser_window_ ? windows[1] : windows[0];
  EXPECT_TRUE(new_window->GetProfile()->IsOffTheRecord());
  EXPECT_NE(params.browser, browser_window_);
  EXPECT_EQ(params.browser, new_window);
  TabListInterface* new_tab_list = TabListInterface::From(new_window);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = new_tab_list->GetTab(0);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the original window is unchanged.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_OffTheRecord_FromIncognitoProfile) {
  // Create a new incognito window.
  BrowserWindowInterface* incognito_window = CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_window);
  ASSERT_EQ(1, incognito_tab_list->GetTabCount());

  // Prepare and execute an OFF_THE_RECORD navigation from the incognito window.
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  NavigateParams params(incognito_window, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>>
      navigate_future;
  Navigate(&params, navigate_future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = navigate_future.Get();
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle->GetWebContents());

  // Observe the navigation in the new tab's WebContents.
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  // Verify a new tab was created in the incognito window and the navigation
  // occurred in it.
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);
  EXPECT_EQ(2, incognito_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = incognito_tab_list->GetTab(1);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the new tab is now the active one.
  EXPECT_EQ(1, incognito_tab_list->GetActiveIndex());
  EXPECT_EQ(new_tab, incognito_tab_list->GetActiveTab());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, EnsureSingleNavigation) {
  const GURL url1 = StartAtURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  TabAdditionObserver tab_observer;
  tab_list_->AddTabListInterfaceObserver(&tab_observer);

  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);

  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  ASSERT_TRUE(tab_observer.counter());
  // If Navigate() navigates twice, this will be 2.
  EXPECT_EQ(1, tab_observer.counter()->finish_count());

  tab_list_->RemoveTabListInterfaceObserver(&tab_observer);
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_SwitchToTab_SameWindow) {
  StartAtURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams open_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  open_params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&open_params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(url2);
  observer.WatchWebContents(handle->GetWebContents());
  observer.Wait();

  ASSERT_EQ(2, tab_list_->GetTabCount());
  tab_list_->HighlightTabs(tab_list_->GetTab(0)->GetHandle(),
                           {tab_list_->GetTab(0)->GetHandle()});
  ASSERT_EQ(0, tab_list_->GetActiveIndex());

  NavigateParams switch_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  switch_params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&switch_params, future.GetCallback());
  EXPECT_FALSE(future.Get());

  EXPECT_EQ(2, tab_list_->GetTabCount());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_SwitchToTab_DifferentWindow) {
  const GURL url1 = StartAtURL("/title1.html");
  BrowserWindowInterface* window2 = CreateNormalBrowserWindow();
  ASSERT_NE(browser_window_, window2);
  TabListInterface* tab_list2 = TabListInterface::From(window2);
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams open_params(window2, url2, ui::PAGE_TRANSITION_LINK);
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&open_params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(url2);
  observer.WatchWebContents(handle->GetWebContents());
  observer.Wait();

  // Open a second tab in window2 and make it active.
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  NavigateParams open_params3(window2, url3, ui::PAGE_TRANSITION_LINK);
  open_params3.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  base::WeakPtr<content::NavigationHandle> handle3 = Navigate(&open_params3);
  ASSERT_TRUE(handle3);
  content::TestNavigationObserver observer3(url3);
  observer3.WatchWebContents(handle3->GetWebContents());
  observer3.Wait();

  ASSERT_EQ(2, tab_list2->GetTabCount());
  ASSERT_EQ(1, tab_list2->GetActiveIndex());
  ASSERT_EQ(2u, GetAllBrowserWindowInterfaces().size());

  NavigateParams switch_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  switch_params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&switch_params, future.GetCallback());
  EXPECT_FALSE(future.Get());

  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
  EXPECT_EQ(2, tab_list2->GetTabCount());
  EXPECT_EQ(0, tab_list2->GetActiveIndex());
  EXPECT_EQ(url2,
            tab_list2->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

// TODO(crbug.com/559246531): Consistently failing on Android Desktop.
#if BUILDFLAG(IS_DESKTOP_ANDROID)
#define MAYBE_Disposition_SwitchToTab_SameWindow_ClosesNtp \
  DISABLED_Disposition_SwitchToTab_SameWindow_ClosesNtp
#else
#define MAYBE_Disposition_SwitchToTab_SameWindow_ClosesNtp \
  Disposition_SwitchToTab_SameWindow_ClosesNtp
#endif
IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       MAYBE_Disposition_SwitchToTab_SameWindow_ClosesNtp) {
  SetTabToNewTabPageWithNoHistory();
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams open_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  open_params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&open_params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(url2);
  observer.WatchWebContents(handle->GetWebContents());
  observer.Wait();

  ASSERT_EQ(2, tab_list_->GetTabCount());
  tab_list_->HighlightTabs(tab_list_->GetTab(0)->GetHandle(),
                           {tab_list_->GetTab(0)->GetHandle()});
  ASSERT_EQ(0, tab_list_->GetActiveIndex());

  NavigateParams switch_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  switch_params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&switch_params, future.GetCallback());
  EXPECT_FALSE(future.Get());

  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(0, tab_list_->GetActiveIndex());
  EXPECT_EQ(url2,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    Disposition_SwitchToTab_SameWindow_NtpWithHistoryNotClosed) {
  // 1. Start at a regular URL.
  const GURL url1 = StartAtURL("/title1.html");

  // 2. Navigate to NTP in the same tab. This tab now has history (can go back
  // to url1).
  ASSERT_TRUE(
      content::NavigateToURL(web_contents_, chrome::ChromeUINewTabURLAsGURL()));
  ASSERT_EQ(1, tab_list_->GetTabCount());
  content::NavigationController& controller = web_contents_->GetController();
  ASSERT_TRUE(controller.CanGoBack());

  // 3. Open another tab with a target URL.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams open_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  open_params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&open_params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(url2);
  observer.WatchWebContents(handle->GetWebContents());
  observer.Wait();

  ASSERT_EQ(2, tab_list_->GetTabCount());
  // Activate the NTP tab.
  tab_list_->ActivateTab(tab_list_->GetTab(0)->GetHandle());
  ASSERT_EQ(0, tab_list_->GetActiveIndex());

  // 4. Switch to the second tab.
  NavigateParams switch_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  switch_params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&switch_params, future.GetCallback());
  EXPECT_FALSE(future.Get());

  // 5. Verify the NTP tab is NOT closed because it has history.
  EXPECT_EQ(2, tab_list_->GetTabCount());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
  EXPECT_EQ(url2,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

// TODO(crbug.com/559228399): Consistently failing on android-desktop-x64-rel.
#if BUILDFLAG(IS_DESKTOP_ANDROID)
#define MAYBE_Disposition_SwitchToTab_DifferentWindow_ClosesNtp \
  DISABLED_Disposition_SwitchToTab_DifferentWindow_ClosesNtp
#else
#define MAYBE_Disposition_SwitchToTab_DifferentWindow_ClosesNtp \
  Disposition_SwitchToTab_DifferentWindow_ClosesNtp
#endif
IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    MAYBE_Disposition_SwitchToTab_DifferentWindow_ClosesNtp) {
  // Set up initial window with an NTP.
  SetTabToNewTabPageWithNoHistory();
  ASSERT_EQ(1, tab_list_->GetTabCount());
  ASSERT_EQ(0, tab_list_->GetActiveIndex());
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Create a second window with a target URL.
  BrowserWindowInterface* window2 = CreateNormalBrowserWindow();
  ASSERT_NE(browser_window_, window2);
  TabListInterface* tab_list2 = TabListInterface::From(window2);
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams open_params(window2, url2, ui::PAGE_TRANSITION_LINK);
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&open_params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(url2);
  observer.WatchWebContents(handle->GetWebContents());
  observer.Wait();

  ASSERT_EQ(1, tab_list2->GetTabCount());
  ASSERT_EQ(2u, GetAllBrowserWindowInterfaces().size());

  // Attempt to switch to the tab in the second window from the NTP in the
  // first.
  NavigateParams switch_params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  switch_params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&switch_params, future.GetCallback());
  EXPECT_FALSE(future.Get());

  // Verify the original NTP tab is closed and the second window's tab is
  // active.
  EXPECT_EQ(0, tab_list_->GetTabCount());  // Original NTP tab should be closed
  EXPECT_EQ(1, tab_list2->GetTabCount());
  EXPECT_EQ(0, tab_list2->GetActiveIndex());
  EXPECT_EQ(url2,
            tab_list2->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_SwitchToTab_BackgroundNtpCloses) {
  // 1. Target URL in the foreground tab.
  const GURL target_url = StartAtURL("/title1.html");
  ASSERT_EQ(1, tab_list_->GetTabCount());
  ASSERT_EQ(0, tab_list_->GetActiveIndex());

  // 2. Open an NTP in a new background tab.
  NavigateParams bg_params(browser_window_, chrome::ChromeUINewTabURLAsGURL(),
                           ui::PAGE_TRANSITION_TYPED);
  bg_params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&bg_params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver bg_observer(handle->GetWebContents());
  bg_observer.Wait();

  ASSERT_EQ(2, tab_list_->GetTabCount());
  ASSERT_EQ(0, tab_list_->GetActiveIndex());  // Target URL tab remains active
  content::WebContents* background_ntp_contents =
      tab_list_->GetTab(1)->GetContents();

  // 3. Switch to the target URL, initiated by the background tab.
  NavigateParams switch_params(browser_window_, target_url,
                               ui::PAGE_TRANSITION_LINK);
  switch_params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  switch_params.source_contents = background_ntp_contents;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&switch_params, future.GetCallback());
  EXPECT_FALSE(future.Get());

  // 4. Verify the background NTP tab is closed, and the target URL tab (Tab 0)
  // remains active.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(0, tab_list_->GetActiveIndex());
  EXPECT_EQ(target_url,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_SwitchToTab_NoMatch_NewForegroundTab_Async) {
  const GURL url1 = StartAtURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  params.source_contents = web_contents_;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  EXPECT_TRUE(handle);
  content::TestNavigationObserver navigation_observer(handle->GetWebContents());
  navigation_observer.Wait();

  EXPECT_EQ(2, tab_list_->GetTabCount());
  EXPECT_EQ(url1, tab_list_->GetTab(0)->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(url2, tab_list_->GetTab(1)->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_SwitchToTab_IgnorePath) {
  // Use two different hosts so IGNORE_AND_NAVIGATE doesn't match both.
  const GURL url1 = embedded_test_server()->GetURL("127.0.0.1", "/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("localhost", "/title2.html");

  // Tab 0 is created by SetUp but let's navigate it to url1.
  CHECK(content::NavigateToURL(web_contents_, url1));

  // Open url2 in a new foreground tab (Tab 1).
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  EXPECT_EQ(2, tab_list_->GetTabCount());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());  // Tab 1 (localhost) is active.

  // Switch to a new path on the first host (127.0.0.1).
  const GURL url3 = embedded_test_server()->GetURL("127.0.0.1", "/title3.html");
  NavigateParams switch_params(browser_window_, url3, ui::PAGE_TRANSITION_LINK);
  switch_params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  switch_params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;

  content::TestNavigationObserver switch_observer(
      tab_list_->GetTab(0)->GetContents());
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&switch_params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> switch_handle = future.Get();
  ASSERT_TRUE(switch_handle);
  switch_observer.Wait();

  // Tab 0 should now be active and navigated to url3.
  EXPECT_EQ(2, tab_list_->GetTabCount());
  EXPECT_EQ(0, tab_list_->GetActiveIndex());
  EXPECT_EQ(url3,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

// TODO(crbug.com/565635841): Times out waiting for navigation.
IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    DISABLED_Disposition_SwitchToTab_NavigatesCurrentTabNtp) {
  SetTabToNewTabPageWithNoHistory();
  ASSERT_EQ(1, tab_list_->GetTabCount());
  ASSERT_EQ(0, tab_list_->GetActiveIndex());

  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  params.source_contents = web_contents_;

  content::TestNavigationObserver navigation_observer(web_contents_);
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  EXPECT_TRUE(handle);
  EXPECT_EQ(url2, handle->GetURL());
  navigation_observer.Wait();

  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(0, tab_list_->GetActiveIndex());
  EXPECT_EQ(url2, web_contents_->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Disposition_SwitchToTab_ChromePages) {
  // 1. Open 3 windows.
  // Window 1: chrome://flags (inactive), about:blank (active)
  const GURL flags_url("chrome://flags");
  NavigateParams params1(browser_window_, flags_url, ui::PAGE_TRANSITION_TYPED);
  params1.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  Navigate(&params1);
  content::TestNavigationObserver observer1(web_contents_);
  observer1.Wait();

  NavigateParams params2(browser_window_, GURL("about:blank"),
                         ui::PAGE_TRANSITION_TYPED);
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params2);
  EXPECT_EQ(2, tab_list_->GetTabCount());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());

  // Window 2: title2.html (inactive), about:blank (active)
  BrowserWindowInterface* window2 = CreateNormalBrowserWindow();
  TabListInterface* tab_list2 = TabListInterface::From(window2);
  const GURL title2_url = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params3(window2, title2_url, ui::PAGE_TRANSITION_TYPED);
  params3.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  Navigate(&params3);
  content::TestNavigationObserver observer3(
      tab_list2->GetActiveTab()->GetContents());
  observer3.Wait();

  NavigateParams params4(window2, GURL("about:blank"),
                         ui::PAGE_TRANSITION_TYPED);
  params4.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params4);
  EXPECT_EQ(2, tab_list2->GetTabCount());
  EXPECT_EQ(1, tab_list2->GetActiveIndex());

  // Window 3: about:blank (active)
  BrowserWindowInterface* window3 = CreateNormalBrowserWindow();
  TabListInterface* tab_list3 = TabListInterface::From(window3);
  NavigateParams params5(window3, GURL("about:blank"),
                         ui::PAGE_TRANSITION_TYPED);
  params5.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  Navigate(&params5);
  EXPECT_EQ(1, tab_list3->GetTabCount());
  EXPECT_EQ(0, tab_list3->GetActiveIndex());

  // 2. Call SWITCH_TO_TAB requesting to go to title2.html
  NavigateParams switch_params1(window3, title2_url,
                                ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  switch_params1.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future1;
  Navigate(&switch_params1, future1.GetCallback());
  EXPECT_FALSE(future1.Get());

  // 3. Assert that the window containing title2.html is the active tab
  EXPECT_EQ(window2, switch_params1.browser);
  EXPECT_EQ(0, tab_list2->GetActiveIndex());
  EXPECT_EQ(title2_url,
            tab_list2->GetActiveTab()->GetContents()->GetLastCommittedURL());

  // 4. Call SWITCH_TO_TAB requesting to go to the chrome://flags page
  NavigateParams switch_params2(window2, flags_url,
                                ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  switch_params2.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future2;
  Navigate(&switch_params2, future2.GetCallback());
  EXPECT_FALSE(future2.Get());

  // 5. Assert that the window containing chrome://flags is the newly active tab
  EXPECT_EQ(browser_window_, switch_params2.browser);
  EXPECT_EQ(0, tab_list_->GetActiveIndex());
  EXPECT_EQ(flags_url,
            tab_list_->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithExplicitTabstripIndex) {
  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0, Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Prepare a navigation with an explicit index of 1.
  // Current state: [Tab0, Tab1, Tab2]
  // Desired state: [Tab0, NewTab, Tab1, Tab2]
  const GURL url_new = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url_new, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.tabstrip_index = 1;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify the tab count increased.
  EXPECT_EQ(4, tab_list_->GetTabCount());

  // Verify the new tab is exactly at index 1.
  tabs::TabInterface* new_tab = tab_list_->GetTab(1);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url_new, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the original Tab1 (which was at index 1) moved to index 2.
  EXPECT_EQ(GURL("about:blank"),
            tab_list_->GetTab(2)->GetContents()->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithExplicitTabstripIndexInvalidIndex) {
  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list: [Tab0, Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Prepare a navigation with an invalid index of 10.
  // Current state: [Tab0, Tab1, Tab2]
  // Expected state: [Tab0, Tab1, Tab2, NewTab]
  const GURL url_new = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url_new, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.tabstrip_index = 10;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify the tab count increased.
  EXPECT_EQ(4, tab_list_->GetTabCount());

  // Verify the new tab is at the final index.
  tabs::TabInterface* new_tab = tab_list_->GetTab(3);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url_new, new_tab->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithExplicitTabstripIndex_BackgroundTab) {
  const GURL url1 = StartAtURL("/title1.html");
  // Create 2 extra tabs to establish a list:[Tab0, Tab1, Tab2].
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  // Set the first tab (Index 0) as active to test insertion logic.
  tabs::TabInterface* source_tab = tab_list_->GetTab(0);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(0, tab_list_->GetActiveIndex());

  // Prepare a navigation with an explicit index of 2.
  // Current state:[Tab0 (active), Tab1, Tab2]
  // Expected state:[Tab0 (active), Tab1, NewTab, Tab2]
  const GURL url_new = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url_new, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params.source_contents = source_tab->GetContents();
  params.tabstrip_index = 2;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify the tab count increased.
  EXPECT_EQ(4, tab_list_->GetTabCount());

  // Verify the new tab is exactly at index 2.
  tabs::TabInterface* new_tab = tab_list_->GetTab(2);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(url_new, new_tab->GetContents()->GetLastCommittedURL());

  // Verify the original Tab2 (which was at index 2) moved to index 3.
  EXPECT_EQ(GURL("about:blank"),
            tab_list_->GetTab(3)->GetContents()->GetVisibleURL());

  // Verify active tab didn't change (still Tab0) preventing focus-stealing.
  EXPECT_EQ(0, tab_list_->GetActiveIndex());
  EXPECT_EQ(source_tab, tab_list_->GetActiveTab());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithWebContents_NewForegroundTab) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1, tab_list_->GetTabCount());

  // Create a WebContents.
  std::unique_ptr<content::WebContents> web_contents = CreateWebContents();

  // Prepare to open a new foreground tab with the existing WebContents.
  NavigateParams params(browser_window_, std::move(web_contents));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  // Navigate and wait for navigation to complete.
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_FALSE(handle);

  // Verify the tab count increased.
  EXPECT_EQ(2, tab_list_->GetTabCount());

  // Verify the new tab used the existing WebContents.
  EXPECT_EQ(params.navigated_or_inserted_contents,
            tab_list_->GetTab(1)->GetContents());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithWebContents_NewBackgroundTab) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1, tab_list_->GetTabCount());

  // Create a WebContents.
  std::unique_ptr<content::WebContents> web_contents = CreateWebContents();

  // Prepare to open a new background tab with the existing WebContents.
  NavigateParams params(browser_window_, std::move(web_contents));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;

  // Navigate and wait for navigation to complete.
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_FALSE(handle);

  // Verify the tab count increased.
  EXPECT_EQ(2, tab_list_->GetTabCount());

  // Verify the new tab used the existing WebContents.
  EXPECT_EQ(params.navigated_or_inserted_contents,
            tab_list_->GetTab(1)->GetContents());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithWebContents_DoesNotClobberNavigation) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1, tab_list_->GetTabCount());

  // Create a WebContents.
  std::unique_ptr<content::WebContents> web_contents = CreateWebContents();
  content::WebContents* raw_web_contents = web_contents.get();

  // 1. Start navigating the WebContents to a target URL *before* inserting it.
  // This simulates what extensions do before calling CreateTab().
  const GURL target_url = embedded_test_server()->GetURL("/title2.html");
  content::NavigationController::LoadURLParams load_params(target_url);
  raw_web_contents->GetController().LoadURLWithParams(load_params);

  // 2. Prepare to open a new foreground tab with the existing WebContents.
  // Note: This NavigateParams constructor leaves params.url empty.
  NavigateParams params(browser_window_, std::move(web_contents));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  content::TestNavigationObserver observer(raw_web_contents);

  // 3. Execute Navigate.
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);

  // Because the contents were inserted, Navigate() should intentionally skip
  // the navigation step and return nullptr.
  EXPECT_FALSE(handle);

  // Wait for the original target_url navigation to finish.
  observer.Wait();

  // Verify the tab count increased.
  EXPECT_EQ(2, tab_list_->GetTabCount());

  // Verify the inserted WebContents survived.
  EXPECT_EQ(raw_web_contents, tab_list_->GetTab(1)->GetContents());

  // Verify the WebContents reached the target URL.
  EXPECT_EQ(target_url, raw_web_contents->GetLastCommittedURL());

  // Verify the new tab used the existing WebContents.
  EXPECT_EQ(params.navigated_or_inserted_contents,
            tab_list_->GetTab(1)->GetContents());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithWebContents_CurrentTab) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1, tab_list_->GetTabCount());

  // Create a WebContents.
  std::unique_ptr<content::WebContents> web_contents = CreateWebContents();
  content::WebContents* raw_web_contents = web_contents.get();

  // Prepare to navigate with CURRENT_TAB and an inserted WebContents.
  // On Android, CURRENT_TAB with contents_to_insert is treated identically to
  // NEW_FOREGROUND_TAB since Android Tabs cannot swap out their underlying
  // WebContents safely in this manner.
  NavigateParams params(browser_window_, std::move(web_contents));
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;

  // Navigate and wait for completion.
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);

  // Navigate() skips the actual navigation step when contents are inserted.
  EXPECT_FALSE(handle);

  // Verify the tab count increased.
  EXPECT_EQ(2, tab_list_->GetTabCount());

  // Verify the new tab used the inserted WebContents and became active.
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
  EXPECT_EQ(raw_web_contents, tab_list_->GetActiveTab()->GetContents());
  EXPECT_EQ(params.navigated_or_inserted_contents, raw_web_contents);
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Navigate_WithWebContents_NewWindow) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Create a WebContents.
  std::unique_ptr<content::WebContents> web_contents = CreateWebContents();
  content::WebContents* raw_web_contents = web_contents.get();

  // Prepare to open a NEW_WINDOW with an inserted WebContents.
  NavigateParams params(browser_window_, std::move(web_contents));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();

  // Navigation step is skipped.
  EXPECT_FALSE(handle);

  // Verify a new window was created.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  // This is not a test of GetAllBrowserWindowInterfaces so we do not assert
  // the order of the returned list here, we just get the new one.
  BrowserWindowInterface* new_window =
      windows[0] == browser_window_ ? windows[1] : windows[0];
  EXPECT_NE(params.browser, browser_window_);
  EXPECT_EQ(params.browser, new_window);

  // Verify the new window consumed the inserted WebContents.
  TabListInterface* new_tab_list = TabListInterface::From(new_window);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  EXPECT_EQ(raw_web_contents, new_tab_list->GetTab(0)->GetContents());
  EXPECT_EQ(params.navigated_or_inserted_contents, raw_web_contents);
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Navigate_WithWebContents_NewPopup) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Create a WebContents.
  std::unique_ptr<content::WebContents> web_contents = CreateWebContents();
  content::WebContents* raw_web_contents = web_contents.get();

  // Prepare to open a NEW_POPUP with an inserted WebContents.
  NavigateParams params(browser_window_, std::move(web_contents));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();

  // Navigation step is skipped.
  EXPECT_FALSE(handle);

  // Verify a new popup window was created.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  // This is not a test of GetAllBrowserWindowInterfaces so we do not assert
  // the order of the returned list here, we just get the new one.
  BrowserWindowInterface* new_window =
      windows[0] == browser_window_ ? windows[1] : windows[0];
  EXPECT_EQ(BrowserWindowInterface::Type::TYPE_POPUP, new_window->GetType());

  // Verify the popup window consumed the inserted WebContents.
  TabListInterface* new_tab_list = TabListInterface::From(new_window);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  EXPECT_EQ(raw_web_contents, new_tab_list->GetTab(0)->GetContents());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Navigate_WithWebContents_OffTheRecord) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());
  ASSERT_FALSE(browser_window_->GetProfile()->IsOffTheRecord());

  // Create an Incognito WebContents.
  Profile* incognito_profile =
      browser_window_->GetProfile()->GetPrimaryOTRProfile(
          /*create_if_needed=*/true);
  content::WebContents::CreateParams create_params(incognito_profile);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  content::WebContents* raw_web_contents = web_contents.get();

  // Prepare to open an OFF_THE_RECORD window with an inserted WebContents.
  NavigateParams params(browser_window_, std::move(web_contents));
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();

  // Navigation step is skipped.
  EXPECT_FALSE(handle);

  // Verify a new window was created.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  // This is not a test of GetAllBrowserWindowInterfaces so we do not assert
  // the order of the returned list here, we just get the new one.
  BrowserWindowInterface* new_window =
      windows[0] == browser_window_ ? windows[1] : windows[0];

  // Verify it's an OTR window.
  EXPECT_TRUE(new_window->GetProfile()->IsOffTheRecord());

  // Verify the new OTR window consumed the inserted WebContents.
  TabListInterface* new_tab_list = TabListInterface::From(new_window);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  EXPECT_EQ(raw_web_contents, new_tab_list->GetTab(0)->GetContents());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_WithWebContents_IgnoreAction) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1, tab_list_->GetTabCount());

  base::WeakPtr<content::WebContents> weak_web_contents;

  // Run in a constrained scope so the NavigateParams is destroyed, which
  // allows us to observe the destruction of the dropped WebContents.
  {
    std::unique_ptr<content::WebContents> web_contents = CreateWebContents();
    weak_web_contents = web_contents->GetWeakPtr();

    NavigateParams params(browser_window_, std::move(web_contents));
    params.disposition = ui::mojom::WindowOpenDisposition::kIgnoreAction;

    base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);

    // IGNORE_ACTION drops out early and returns nullptr.
    EXPECT_FALSE(handle);

    // Verify nothing changed in the current window.
    EXPECT_EQ(1, tab_list_->GetTabCount());
    EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());

    // The WebContents should still be alive at this point, safely owned by
    // the `params` object.
    EXPECT_TRUE(weak_web_contents);
  }

  // Once `params` goes out of scope, the unique_ptr<WebContents> it holds
  // is destroyed, so the weak pointer should now be invalidated.
  EXPECT_FALSE(weak_web_contents);
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, AttachNavigationUIData) {
  const GURL url1 = StartAtURL("/title1.html");

  // Prepare and execute a CURRENT_TAB navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = web_contents_;

  NavigationUIDataObserver ui_data_observer(web_contents_);
  content::TestNavigationObserver navigation_observer(web_contents_);

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  navigation_observer.Wait();

  // Verify that NavigationUIData is attached on Android.
  EXPECT_TRUE(ui_data_observer.last_navigation_ui_data());
}

// The bookmark bar sets the bookmark ID from the OpenURL() callback, so for a
// new window the callback must run before the navigation finishes.
IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       OpenURL_NewWindow_CallbackCanSetNavigationData) {
  const GURL url = embedded_test_server()->GetURL("/title2.html");
  constexpr int64_t kBookmarkId = 42;
  content::WebContents* new_contents = nullptr;
  std::unique_ptr<NavigationUIDataObserver> ui_data_observer;
  BrowserCreatedWaiter window_waiter;
  browser_window_->OpenURL(
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kNewWindow,
          ui::PAGE_TRANSITION_AUTO_BOOKMARK),
      base::BindLambdaForTesting([&](content::NavigationHandle& handle) {
        new_contents = handle.GetWebContents();
        ui_data_observer =
            std::make_unique<NavigationUIDataObserver>(new_contents);
        if (auto* ui_data = static_cast<ChromeNavigationUIData*>(
                handle.GetNavigationUIData())) {
          ui_data->set_bookmark_id(kBookmarkId);
        }
      }));

  // The callback runs as soon as the navigation starts.
  ASSERT_TRUE(new_contents);
  content::TestNavigationObserver navigation_observer(new_contents);
  navigation_observer.Wait();
  ASSERT_TRUE(window_waiter.Wait());

  EXPECT_EQ(kBookmarkId, ui_data_observer->last_bookmark_id());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, Disposition_IgnoreAction) {
  const GURL url1 = StartAtURL("/title1.html");

  // Prepare and execute a IGNORE_ACTION navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kIgnoreAction;
  params.source_contents = nullptr;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  EXPECT_FALSE(handle);

  // Verify the navigation was ignored and params updated.
  EXPECT_EQ(nullptr, params.browser);
  EXPECT_EQ(web_contents_, params.source_contents);
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetTabCount());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Async_Disposition_IgnoreAction) {
  const GURL url1 = StartAtURL("/title1.html");

  // Prepare and execute a IGNORE_ACTION navigation.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kIgnoreAction;
  params.source_contents = nullptr;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  base::WeakPtr<content::NavigationHandle> handle = future.Get();
  EXPECT_FALSE(handle);

  // Verify the navigation was ignored and params updated.
  EXPECT_EQ(nullptr, params.browser);
  EXPECT_EQ(web_contents_, params.source_contents);
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetTabCount());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    Navigate_FromPopup_FallbackToExistingNormalBrowser_Foreground) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Create a popup window.
  BrowserWindowInterface* popup_window = CreatePopupBrowserWindow();
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  // Trigger a NEW_FOREGROUND_TAB navigation from the popup window.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(popup_window, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify navigation fell back to the normal browser window (browser_window_).
  EXPECT_EQ(params.browser, browser_window_);
  EXPECT_EQ(2, tab_list_->GetTabCount());
  tabs::TabInterface* new_tab = tab_list_->GetTab(1);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    Navigate_FromPopup_FallbackToExistingNormalBrowser_Background) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Create a popup window.
  BrowserWindowInterface* popup_window = CreatePopupBrowserWindow();
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  // Trigger a NEW_BACKGROUND_TAB navigation from the popup window.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(popup_window, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify navigation fell back to the normal browser window, and the
  // disposition was upgraded to NEW_FOREGROUND_TAB.
  EXPECT_EQ(params.browser, browser_window_);
  EXPECT_EQ(params.disposition,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(2, tab_list_->GetTabCount());
  tabs::TabInterface* new_tab = tab_list_->GetTab(1);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       Navigate_FromPopup_CurrentTab_NoFallback) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Create a popup window.
  BrowserWindowInterface* popup_window = CreatePopupBrowserWindow();
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  TabListInterface* popup_tab_list = TabListInterface::From(popup_window);
  ASSERT_EQ(1, popup_tab_list->GetTabCount());
  content::WebContents* popup_contents =
      popup_tab_list->GetTab(0)->GetContents();

  // Trigger a CURRENT_TAB navigation from the popup window.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(popup_window, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  params.source_contents = popup_contents;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify navigation stayed in the popup window.
  EXPECT_EQ(params.browser, popup_window);
  EXPECT_EQ(url2, popup_contents->GetLastCommittedURL());
  EXPECT_EQ(1, popup_tab_list->GetTabCount());

  // Normal browser unchanged.
  EXPECT_EQ(1, tab_list_->GetTabCount());
  EXPECT_EQ(url1, web_contents_->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    Navigate_FromIncognitoPopup_FallbackToNewWindow_ReturnsNull) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Get the incognito profile.
  Profile* incognito_profile =
      GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  // Create an incognito popup window (but no incognito normal window).
  BrowserWindowInterface* popup_window =
      CreatePopupBrowserWindow(incognito_profile);
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  // Trigger a synchronous NEW_FOREGROUND_TAB navigation from the incognito
  // popup window. Since no incognito normal window exists, it should upgrade
  // to NEW_WINDOW. Synchronous Navigate() does not support NEW_WINDOW and will
  // return nullptr.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(popup_window, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  EXPECT_FALSE(handle);

  // Verify no new window was created.
  windows = GetAllBrowserWindowInterfaces();
  EXPECT_EQ(2u, windows.size());
}

// TODO(crbug.com/529550838): Flaky on all (android-desktop) builders.
IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    DISABLED_Async_Navigate_FromIncognitoPopup_FallbackToNewWindow) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Get the incognito profile.
  Profile* incognito_profile =
      GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  // Create an incognito popup window (but no incognito normal window).
  BrowserWindowInterface* popup_window =
      CreatePopupBrowserWindow(incognito_profile);
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  // Trigger an asynchronous NEW_FOREGROUND_TAB navigation from the incognito
  // popup window. Since no incognito normal window exists, it should upgrade
  // to NEW_WINDOW and create one.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(popup_window, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  content::WebContents* new_contents = params.navigated_or_inserted_contents;
  ASSERT_TRUE(new_contents);
  content::TestNavigationObserver observer(new_contents);
  ASSERT_TRUE(future.Wait());
  observer.Wait();

  // Verify a new incognito normal window was created.
  windows = GetAllBrowserWindowInterfaces();
  ASSERT_EQ(3u, windows.size());

  EXPECT_EQ(params.disposition, ui::mojom::WindowOpenDisposition::kNewWindow);
  EXPECT_NE(params.browser, popup_window);
  EXPECT_NE(params.browser, browser_window_);
  EXPECT_EQ(params.browser->GetType(), BrowserWindowInterface::TYPE_NORMAL);
  EXPECT_TRUE(params.browser->GetProfile()->IsOffTheRecord());

  TabListInterface* new_tab_list = TabListInterface::From(params.browser);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  EXPECT_EQ(url2,
            new_tab_list->GetTab(0)->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    Navigate_FromIncognitoPopup_FallbackToExistingIncognitoBrowser) {
  const GURL url1 = StartAtURL("/title1.html");

  // Create an incognito normal window.
  BrowserWindowInterface* incognito_normal_window =
      CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_normal_window);
  ASSERT_EQ(1, incognito_tab_list->GetTabCount());

  // Create an incognito popup window.
  BrowserWindowInterface* popup_window =
      CreatePopupBrowserWindow(incognito_normal_window->GetProfile());

  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(3u, windows.size());

  // Trigger a NEW_FOREGROUND_TAB navigation from the incognito popup window.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(popup_window, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify navigation fell back to the incognito normal window.
  EXPECT_EQ(params.browser, incognito_normal_window);
  EXPECT_EQ(2, incognito_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = incognito_tab_list->GetTab(1);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(1, incognito_tab_list->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, TabStripAddTypes_AddActive) {
  const GURL url1 = StartAtURL("/title1.html");

  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params1(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params1.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  base::WeakPtr<content::NavigationHandle> handle1 = Navigate(&params1);
  ASSERT_TRUE(handle1);

  EXPECT_TRUE(params1.tabstrip_add_types & AddTabTypes::ADD_ACTIVE);
  EXPECT_EQ(params1.navigated_or_inserted_contents,
            tab_list_->GetActiveTab()->GetContents());

  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  NavigateParams params2(browser_window_, url3, ui::PAGE_TRANSITION_LINK);
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  params2.tabstrip_add_types |= AddTabTypes::ADD_ACTIVE;

  base::WeakPtr<content::NavigationHandle> handle2 = Navigate(&params2);
  ASSERT_TRUE(handle2);

  EXPECT_FALSE(params2.tabstrip_add_types & AddTabTypes::ADD_ACTIVE);
  EXPECT_NE(params2.navigated_or_inserted_contents,
            tab_list_->GetActiveTab()->GetContents());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest, TabStripAddTypes_AddPinned) {
  const GURL url1 = StartAtURL("/title1.html");

  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.tabstrip_add_types |= AddTabTypes::ADD_PINNED;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);

  tabs::TabInterface* new_tab = tabs::TabInterface::MaybeGetFromContents(
      params.navigated_or_inserted_contents);
  ASSERT_TRUE(new_tab);
  EXPECT_TRUE(new_tab->IsPinned());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       TabStripAddTypes_InheritOpener) {
  const GURL url1 = StartAtURL("/title1.html");

  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params1(browser_window_, url2, ui::PAGE_TRANSITION_LINK);
  params1.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params1.source_contents = web_contents_;
  params1.tabstrip_add_types &= ~AddTabTypes::ADD_INHERIT_OPENER;
  params1.user_gesture = false;

  base::WeakPtr<content::NavigationHandle> handle1 = Navigate(&params1);
  ASSERT_TRUE(handle1);

  TabAndroid* new_tab1_android =
      TabAndroid::FromWebContents(params1.navigated_or_inserted_contents);
  ASSERT_TRUE(new_tab1_android);
  EXPECT_EQ(-1, new_tab1_android->GetParentId());

  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  NavigateParams params2(browser_window_, url3, ui::PAGE_TRANSITION_LINK);
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params2.source_contents = web_contents_;
  params2.tabstrip_add_types |= AddTabTypes::ADD_INHERIT_OPENER;

  base::WeakPtr<content::NavigationHandle> handle2 = Navigate(&params2);
  ASSERT_TRUE(handle2);

  TabAndroid* source_tab_android = TabAndroid::FromWebContents(web_contents_);
  TabAndroid* new_tab2_android =
      TabAndroid::FromWebContents(params2.navigated_or_inserted_contents);
  ASSERT_TRUE(new_tab2_android);
  EXPECT_EQ(source_tab_android->GetAndroidId(),
            new_tab2_android->GetParentId());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    NullBrowser_NewForegroundTabDisposition_OpenTabInBrowserWithMatchingProfile) {
  const GURL url1 = StartAtURL("/title1.html");
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Trigger a NEW_FOREGROUND_TAB navigation with a null browser.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(GetProfile(), url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.browser = nullptr;

  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(handle->GetWebContents());
  observer.Wait();

  // Verify navigation fell back to the normal browser window.
  EXPECT_EQ(params.browser, browser_window_);
  EXPECT_EQ(2, tab_list_->GetTabCount());
  tabs::TabInterface* new_tab = tab_list_->GetTab(1);
  EXPECT_EQ(url2, new_tab->GetContents()->GetLastCommittedURL());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    AsyncNavigate_NullBrowser_NewWindowDisposition_OpenUrlInNewWindow) {
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());

  // Trigger an asynchronous NEW_WINDOW navigation with a null browser.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(GetProfile(), url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  params.browser = nullptr;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  content::WebContents* new_contents = params.navigated_or_inserted_contents;
  ASSERT_TRUE(new_contents);
  content::TestNavigationObserver observer(new_contents);
  ASSERT_TRUE(future.Wait());
  observer.Wait();

  // Verify a new normal window was created.
  std::vector<BrowserWindowInterface*> windows =
      GetAllBrowserWindowInterfaces();
  ASSERT_EQ(2u, windows.size());

  EXPECT_EQ(params.disposition, ui::mojom::WindowOpenDisposition::kNewWindow);
  EXPECT_NE(params.browser, browser_window_);
  EXPECT_EQ(params.browser->GetType(), BrowserWindowInterface::TYPE_NORMAL);
  EXPECT_FALSE(params.browser->GetProfile()->IsOffTheRecord());

  TabListInterface* new_tab_list = TabListInterface::From(params.browser);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  EXPECT_EQ(url2,
            new_tab_list->GetTab(0)->GetContents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigateAndroidBrowserTest,
                       NullBrowser_SwitchToTabDisposition_ActivateTargetTab) {
  // 1. Create a second window and navigate it to url2.
  const GURL url1 = StartAtURL("/title1.html");
  BrowserWindowInterface* window2 = CreateNormalBrowserWindow();
  ASSERT_NE(browser_window_, window2);
  TabListInterface* tab_list2 = TabListInterface::From(window2);
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams open_params(window2, url2, ui::PAGE_TRANSITION_LINK);
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&open_params);
  ASSERT_TRUE(handle);
  content::TestNavigationObserver observer(url2);
  observer.WatchWebContents(handle->GetWebContents());
  observer.Wait();

  // Open a second tab in window2 and make it active.
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  NavigateParams open_params3(window2, url3, ui::PAGE_TRANSITION_LINK);
  open_params3.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  base::WeakPtr<content::NavigationHandle> handle3 = Navigate(&open_params3);
  ASSERT_TRUE(handle3);
  content::TestNavigationObserver observer3(url3);
  observer3.WatchWebContents(handle3->GetWebContents());
  observer3.Wait();

  ASSERT_EQ(2, tab_list2->GetTabCount());
  ASSERT_EQ(1, tab_list2->GetActiveIndex());
  ASSERT_EQ(2u, GetAllBrowserWindowInterfaces().size());

  // 2. Trigger SWITCH_TO_TAB navigation with a null browser.
  NavigateParams params(GetProfile(), url2, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  params.browser = nullptr;

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  // Navigation doesn't actually happen since tab is already at url2.
  EXPECT_FALSE(future.Get());

  // 3. Verify it found window2 and activated it.
  EXPECT_EQ(params.browser, window2);
  EXPECT_EQ(0, tab_list2->GetActiveIndex());
  EXPECT_EQ(url2,
            tab_list2->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

// This test verifies that the user agent override is set correctly for
// browser-initiated navigations across combinations of content settings
// and window open dispositions.
class NavigateAndroidUserAgentOverrideBrowserTest
    : public NavigateAndroidBrowserTest,
      public testing::WithParamInterface<
          std::tuple<ContentSetting, ui::mojom::WindowOpenDisposition>> {
 public:
  ContentSetting GetContentSetting() const { return std::get<0>(GetParam()); }
  ui::mojom::WindowOpenDisposition GetDisposition() const {
    return std::get<1>(GetParam());
  }

 protected:
  // Navigates using the given NavigateParams and returns the last committed
  // NavigationEntry.
  content::NavigationEntry* NavigateAndWait(NavigateParams* params) {
    // Watch all WebContents before navigating, since a new window's page may
    // finish loading before the callback runs.
    content::TestNavigationObserver observer(params->url);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
    Navigate(params, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    observer.Wait();

    content::WebContents* contents = params->navigated_or_inserted_contents;
    EXPECT_TRUE(contents);
    return contents ? contents->GetController().GetLastCommittedEntry()
                    : nullptr;
  }
};

IN_PROC_BROWSER_TEST_P(NavigateAndroidUserAgentOverrideBrowserTest,
                       RespectsDesktopSiteContentSettings) {
  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(content_settings);

  const GURL url = embedded_test_server()->GetURL("/title1.html");

  content_settings->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::REQUEST_DESKTOP_SITE, GetContentSetting());

  NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = GetDisposition();
  if (GetDisposition() == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    params.source_contents = web_contents_;
  }

  content::NavigationEntry* entry = NavigateAndWait(&params);
  ASSERT_TRUE(entry);
  bool expected_is_overriding_user_agent =
      GetContentSetting() == CONTENT_SETTING_ALLOW;
  EXPECT_EQ(expected_is_overriding_user_agent,
            entry->GetIsOverridingUserAgent());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    NavigateAndroidUserAgentOverrideBrowserTest,
    testing::Combine(
        testing::Values(CONTENT_SETTING_BLOCK, CONTENT_SETTING_ALLOW),
        testing::Values(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                        ui::mojom::WindowOpenDisposition::kCurrentTab,
                        ui::mojom::WindowOpenDisposition::kNewWindow)));

// Verifies that for browser-initiated navigations, navigating within
// CURRENT_TAB from an ALLOW site to a BLOCK site resets the user agent
// override (exercising UA_OVERRIDE_FALSE).
IN_PROC_BROWSER_TEST_F(NavigateAndroidUserAgentOverrideBrowserTest,
                       UserAgentOverride_CurrentTab_AllowToBlock) {
  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(content_settings);

  auto navigate_in_current_tab = [&](const GURL& url) {
    NavigateParams params(browser_window_, url, ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
    params.source_contents = web_contents_;
    return NavigateAndWait(&params);
  };

  const GURL desktop_url = embedded_test_server()->GetURL("/title1.html");
  const GURL mobile_url = embedded_test_server()->GetURL("/title2.html");

  // 1. Navigate to desktop_url with ALLOW (Desktop site) in CURRENT_TAB.
  content_settings->SetContentSettingDefaultScope(
      desktop_url, desktop_url, ContentSettingsType::REQUEST_DESKTOP_SITE,
      CONTENT_SETTING_ALLOW);
  content::NavigationEntry* entry1 = navigate_in_current_tab(desktop_url);
  ASSERT_TRUE(entry1);
  EXPECT_TRUE(entry1->GetIsOverridingUserAgent());

  // 2. Set content setting to BLOCK (Mobile site) so navigating to mobile_url
  // in CURRENT_TAB exercises UA_OVERRIDE_FALSE.
  content_settings->SetContentSettingDefaultScope(
      mobile_url, mobile_url, ContentSettingsType::REQUEST_DESKTOP_SITE,
      CONTENT_SETTING_BLOCK);

  TabAndroid* tab_android = TabAndroid::FromWebContents(web_contents_);
  ASSERT_TRUE(tab_android);
  EXPECT_EQ(content::NavigationController::UA_OVERRIDE_FALSE,
            tab_android->CalculateUserAgentOverrideOption(mobile_url));

  content::NavigationEntry* entry2 = navigate_in_current_tab(mobile_url);
  ASSERT_TRUE(entry2);
  EXPECT_FALSE(entry2->GetIsOverridingUserAgent());
}

// Verifies new-window navigations from an Incognito window when
// `kAndroidOpenIncognitoAsWindow` is disabled (i.e. `ChromeTabbedActivity` uses
// `SupportedProfileType.MIXED`).
class NavigateAndroidMixedProfileBrowserTest
    : public NavigateAndroidBrowserTest {
 public:
  NavigateAndroidMixedProfileBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        feed::kAndroidOpenIncognitoAsWindow);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// TODO(crbug.com/589906741): Flaky TestFuture timeout on Desktop Android CI.
IN_PROC_BROWSER_TEST_F(
    NavigateAndroidMixedProfileBrowserTest,
    DISABLED_Async_Disposition_NewWindow_FromIncognitoProfile) {
  BrowserWindowInterface* incognito_window = CreateIncognitoBrowserWindow();
  ASSERT_NE(incognito_window, nullptr);
  ASSERT_TRUE(incognito_window->GetProfile()->IsOffTheRecord());
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_window);
  ASSERT_NE(incognito_tab_list, nullptr);
  ASSERT_EQ(1, incognito_tab_list->GetTabCount());

  const GURL target_url = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params(incognito_window, target_url,
                        ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;

  // Watch for the new window's WebContents before navigating, so the
  // navigation can't finish before the observer exists.
  content::TestNavigationObserver navigation_observer(target_url);
  navigation_observer.StartWatchingNewWebContents();

  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());
  // The page starts loading before the new window is ready, so the callback
  // runs without a handle once the window is ready.
  ASSERT_TRUE(future.Wait());
  ASSERT_TRUE(params.navigated_or_inserted_contents);

  navigation_observer.Wait();

  BrowserWindowInterface* new_incognito_window = params.browser;
  ASSERT_NE(new_incognito_window, nullptr);
  EXPECT_NE(new_incognito_window, incognito_window);
  EXPECT_TRUE(new_incognito_window->GetProfile()->IsOffTheRecord());

  TabListInterface* new_tab_list = TabListInterface::From(new_incognito_window);
  ASSERT_NE(new_tab_list, nullptr);
  EXPECT_EQ(1, new_tab_list->GetTabCount());
  tabs::TabInterface* new_tab = new_tab_list->GetActiveTab();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(target_url, new_tab->GetContents()->GetLastCommittedURL());

  // Original incognito window still has its single initial tab.
  EXPECT_EQ(1, incognito_tab_list->GetTabCount());
}

IN_PROC_BROWSER_TEST_F(
    NavigateAndroidBrowserTest,
    Navigate_NewForegroundTab_AutoToplevel_LaunchTypeAndIndex) {
  StartAtURL("/title1.html");
  CreateTabs(2);
  ASSERT_EQ(3, tab_list_->GetTabCount());

  tabs::TabInterface* source_tab = tab_list_->GetTab(1);
  tab_list_->ActivateTab(source_tab->GetHandle());
  ASSERT_EQ(1, tab_list_->GetActiveIndex());

  // Default foreground AUTO_TOPLEVEL without user gesture uses
  // FROM_AUTO_TOPLEVEL and appends to the end.
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  NavigateParams params_default(browser_window_, url2,
                                ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params_default.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params_default.source_contents = source_tab->GetContents();
  params_default.user_gesture = false;

  base::WeakPtr<content::NavigationHandle> handle_default =
      Navigate(&params_default);
  ASSERT_TRUE(handle_default);
  content::WebContents* contents_default = handle_default->GetWebContents();
  ASSERT_TRUE(contents_default);
  content::TestNavigationObserver observer_default(contents_default);
  observer_default.Wait();

  EXPECT_EQ(4, tab_list_->GetTabCount());
  EXPECT_EQ(3, tab_list_->GetActiveIndex());
  TabAndroid* tab_default = TabAndroid::FromWebContents(contents_default);
  ASSERT_TRUE(tab_default);
  EXPECT_EQ(static_cast<int>(TabModel::TabLaunchType::FROM_AUTO_TOPLEVEL),
            tab_default->GetTabLaunchTypeAtCreation());

  // Explicit tabstrip_index with foreground AUTO_TOPLEVEL still uses
  // FROM_AUTO_TOPLEVEL (even when source_contents + user_gesture=true) and
  // respects the requested index.
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  NavigateParams params_indexed(browser_window_, url3,
                                ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params_indexed.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params_indexed.source_contents = source_tab->GetContents();
  params_indexed.tabstrip_index = 1;

  base::WeakPtr<content::NavigationHandle> handle_indexed =
      Navigate(&params_indexed);
  ASSERT_TRUE(handle_indexed);
  content::WebContents* contents_indexed = handle_indexed->GetWebContents();
  ASSERT_TRUE(contents_indexed);
  content::TestNavigationObserver observer_indexed(contents_indexed);
  observer_indexed.Wait();

  EXPECT_EQ(5, tab_list_->GetTabCount());
  EXPECT_EQ(1, tab_list_->GetActiveIndex());
  TabAndroid* tab_indexed = TabAndroid::FromWebContents(contents_indexed);
  ASSERT_TRUE(tab_indexed);
  EXPECT_EQ(tab_indexed, tab_list_->GetActiveTab());
  EXPECT_EQ(static_cast<int>(TabModel::TabLaunchType::FROM_AUTO_TOPLEVEL),
            tab_indexed->GetTabLaunchTypeAtCreation());
}
