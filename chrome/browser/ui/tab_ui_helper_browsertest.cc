// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tab_ui_helper.h"

#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/task/cancelable_task_tracker.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/performance_controls/test_support/memory_saver_browser_test_mixin.h"
#include "chrome/browser/ui/sad_tab_helper.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_network_state.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/prerender_test_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

namespace {
class MockTabUIHelperSubscriber {
 public:
  explicit MockTabUIHelperSubscriber(TabUIHelper* tab_ui_helper) {
    tab_ui_change_subscription_ =
        tab_ui_helper->AddTabUIChangeCallback(base::BindRepeating(
            &MockTabUIHelperSubscriber::OnTabUIChange, base::Unretained(this)));
  }
  ~MockTabUIHelperSubscriber() = default;

  MOCK_METHOD(void, OnTabUIChange, ());

 private:
  base::CallbackListSubscription title_change_subscription_;
  base::CallbackListSubscription tab_ui_change_subscription_;
};
}  // namespace

class TabUIHelperBrowserTest
    : public MemorySaverBrowserTestMixin<InProcessBrowserTest> {
 public:
};

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, TitleChangeIsNotified) {
  ASSERT_NE(ui_test_utils::NavigateToURL(
                browser(), embedded_test_server()->GetURL("/title2.html")),
            nullptr);
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetActiveTab();
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  EXPECT_EQ(tab_ui_helper->GetTitle(), u"Title Of Awesomeness");
  auto title_change_subscriber =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*title_change_subscriber, OnTabUIChange())
      .Times(testing::AnyNumber());
  ASSERT_NE(ui_test_utils::NavigateToURL(
                browser(), embedded_test_server()->GetURL("/title3.html")),
            nullptr);
  EXPECT_EQ(tab_ui_helper->GetTitle(), u"Title Of More Awesomeness");
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, DiscardUiChangeIsNotified) {
  ASSERT_NE(ui_test_utils::NavigateToURL(browser(), GetURL()), nullptr);
  ASSERT_TRUE(AddTabAtIndex(1, GetURL(), ui::PAGE_TRANSITION_TYPED));
  browser()->tab_strip_model()->SelectTabAt(0);
  ForceRefreshMemoryMetricsAndWait();
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetTabAtIndex(1);
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);

  // The tab shouldn't show discard UI and have any memory savings since
  // the tab isn't discarded yet.
  EXPECT_FALSE(tab_ui_helper->ShouldShowDiscardStatus());
  EXPECT_FALSE(tab_ui_helper->GetDiscardedMemorySavings().has_value());

  // Discarding the tab should trigger a UI change.
  auto tab_ui_change_waiter =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange());
  TryDiscardTabAt(1);
  ASSERT_TRUE(tab_interface->GetContents()->WasDiscarded());
  EXPECT_TRUE(tab_ui_helper->ShouldShowDiscardStatus());
  EXPECT_TRUE(tab_ui_helper->GetDiscardedMemorySavings().has_value());
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, NotifyWhenTabVisibilityChanges) {
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GetURL(), ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  TabStripModel* const tab_strip_model = browser()->tab_strip_model();
  tabs::TabInterface* const background_tab = tab_strip_model->GetTabAtIndex(1);
  TabUIHelper* const background_tab_ui_helper =
      TabUIHelper::From(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());
  EXPECT_FALSE(
      background_tab_ui_helper->was_active_at_least_once_for_testing());

  tab_strip_model->SelectTabAt(1);
  EXPECT_TRUE(background_tab->IsActivated());
  EXPECT_TRUE(background_tab_ui_helper->was_active_at_least_once_for_testing());
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, SettingAttentionIsNotified) {
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetActiveTab();
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  EXPECT_FALSE(tab_ui_helper->needs_attention());

  // Setting the attention will trigger a callback.
  auto tab_ui_change_waiter =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange()).Times(1);
  tab_ui_helper->SetNeedsAttention(true);
  EXPECT_TRUE(tab_ui_helper->needs_attention());
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, PinningTabIsNotified) {
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetActiveTab();
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  ASSERT_FALSE(tab_interface->IsPinned());

  // Pinning the tab will trigger a callback.
  auto tab_ui_change_waiter =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange()).Times(1);
  browser()->tab_strip_model()->SetTabPinned(0, true);
  ASSERT_TRUE(tab_interface->IsPinned());
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, NetworkStateChangeIsNotified) {
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetActiveTab();
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  ASSERT_EQ(tab_ui_helper->GetTabNetworkState(), tabs::TabNetworkState::kNone);

  // Pinning the tab will trigger a callback.
  auto tab_ui_change_waiter =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange())
      .Times(testing::AnyNumber());
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GetURL(), ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  EXPECT_EQ(tab_ui_helper->GetTabNetworkState(), tabs::TabNetworkState::kNone);
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, TabCrashStateChangeIsNotified) {
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetActiveTab();
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  ASSERT_FALSE(tab_ui_helper->IsCrashed());

  auto tab_ui_change_waiter =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange())
      .Times(testing::AnyNumber());
  content::CrashTab(tab_interface->GetContents());
  EXPECT_TRUE(tab_ui_helper->IsCrashed());
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest, ShouldHideThrobberIsNotified) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  tabs::TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  ASSERT_FALSE(tab_ui_helper->ShouldHideThrobber());

  auto tab_ui_change_waiter =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange());
  tab_ui_helper->SetCreatedBySessionRestore(true);
  EXPECT_TRUE(tab_ui_helper->ShouldHideThrobber());
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest,
                       PendingNavigationStateChangeIsNotified) {
  ASSERT_NE(ui_test_utils::NavigateToURL(
                browser(), embedded_test_server()->GetURL("/title2.html")),
            nullptr);
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetActiveTab();
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  ASSERT_EQ(tab_ui_helper->GetTitle(), u"Title Of Awesomeness");

  const GURL pending_navigation_url("https://example.com/deferred");
  HistoryServiceFactory::GetForProfile(browser()->GetProfile(),
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->AddPage(pending_navigation_url, base::Time::Now(),
                history::SOURCE_BROWSED);
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);
  FaviconServiceFactory::GetForProfile(browser()->GetProfile(),
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->SetFavicons({pending_navigation_url},
                    GURL("https://example.com/favicon.ico"),
                    favicon_base::IconType::kFavicon,
                    gfx::Image::CreateFrom1xBitmap(bitmap));

  base::RunLoop favicon_run_loop;
  auto tab_ui_change_waiter =
      std::make_unique<MockTabUIHelperSubscriber>(tab_ui_helper);
  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange())
      .WillOnce(testing::Return())
      .WillOnce([&favicon_run_loop]() { favicon_run_loop.Quit(); });

  tab_ui_helper->SetPendingNavigationState(pending_navigation_url,
                                           u"Deferred Title");
  EXPECT_EQ(tab_ui_helper->GetTitle(), u"Deferred Title");

  favicon_run_loop.Run();
  EXPECT_FALSE(tab_ui_helper->GetFavicon().IsEmpty());

  EXPECT_CALL(*tab_ui_change_waiter, OnTabUIChange()).Times(1);
  tab_ui_helper->ClearPendingNavigationState();
  EXPECT_EQ(tab_ui_helper->GetTitle(), u"Title Of Awesomeness");
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest,
                       PendingNavigationStateUsesDefaultFaviconWhenUncached) {
  ASSERT_NE(ui_test_utils::NavigateToURL(
                browser(), embedded_test_server()->GetURL("/title2.html")),
            nullptr);
  tabs::TabInterface* const tab_interface =
      browser()->tab_strip_model()->GetActiveTab();
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);

  const GURL uncached_url("https://example.com/uncached-deferred");
  tab_ui_helper->SetPendingNavigationState(uncached_url, u"Deferred Title");
  EXPECT_EQ(tab_ui_helper->GetTitle(), u"Deferred Title");

  // Even before FaviconService responds, GetFavicon() should return a non-empty
  // fallback (the default favicon) rather than an empty ImageModel.
  EXPECT_FALSE(tab_ui_helper->GetFavicon().IsEmpty());

  // Flush the pending FaviconService lookup for `uncached_url` and confirm
  // GetFavicon() still returns a non-empty fallback when no favicon is cached.
  base::CancelableTaskTracker tracker;
  base::RunLoop favicon_run_loop;
  FaviconServiceFactory::GetForProfile(browser()->GetProfile(),
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->GetFaviconImageForPageURL(
          uncached_url,
          base::BindOnce(
              [](base::OnceClosure quit_closure,
                 const favicon_base::FaviconImageResult& result) {
                EXPECT_TRUE(result.image.IsEmpty());
                std::move(quit_closure).Run();
              },
              favicon_run_loop.QuitClosure()),
          &tracker);
  favicon_run_loop.Run();

  EXPECT_FALSE(tab_ui_helper->GetFavicon().IsEmpty());
}

IN_PROC_BROWSER_TEST_F(TabUIHelperBrowserTest,
                       ClosingCrashedTabWithNeedsReload) {
  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;

  ASSERT_NE(ui_test_utils::NavigateToURL(
                browser(), embedded_test_server()->GetURL("/title1.html")),
            nullptr);
  ASSERT_TRUE(AddTabAtIndex(1, embedded_test_server()->GetURL("/title2.html"),
                            ui::PAGE_TRANSITION_TYPED));

  TabStripModel* const tab_strip_model = browser()->tab_strip_model();
  ASSERT_EQ(tab_strip_model->active_index(), 1);
  tabs::TabInterface* const crashed_tab = tab_strip_model->GetTabAtIndex(1);
  content::WebContents* const crashed_contents = crashed_tab->GetContents();

  // Crash the active tab so that SadTabHelper installs the SadTab overlay view,
  // hiding the underlying WebView NativeViewHost (and making the WebContents
  // occluded/hidden).
  content::CrashTab(crashed_contents);
  ASSERT_TRUE(TabUIHelper::From(crashed_tab)->IsCrashed());
  ASSERT_NE(SadTabHelper::From(crashed_tab)->sad_tab(), nullptr);

  // Mark the crashed tab's NavigationController as needing reload so that when
  // ~SadTabController detaches the crashed overlay view and restores the
  // NativeViewHost's visibility during DestroyTabFeatures(),
  // NavigationControllerImpl::SetActive(true) triggers LoadIfNecessary()
  // synchronously while TabFeatures is mid-destruction and
  // tab->GetTabFeatures() is nullptr.
  crashed_contents->GetController().SetNeedsReload();

  tab_strip_model->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
}

class TabUIHelperWithPrerenderingTest : public InProcessBrowserTest {
 public:
  TabUIHelperWithPrerenderingTest()
      : prerender_test_helper_(base::BindRepeating(
            &TabUIHelperWithPrerenderingTest::GetWebContents,
            base::Unretained(this))) {}
  ~TabUIHelperWithPrerenderingTest() override = default;
  TabUIHelperWithPrerenderingTest(const TabUIHelperWithPrerenderingTest&) =
      delete;
  TabUIHelperWithPrerenderingTest& operator=(
      const TabUIHelperWithPrerenderingTest&) = delete;

  void SetUp() override {
    prerender_test_helper_.RegisterServerRequestMonitor(embedded_test_server());
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  content::test::PrerenderTestHelper& prerender_test_helper() {
    return prerender_test_helper_;
  }

  content::WebContents* GetWebContents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

 private:
  content::test::PrerenderTestHelper prerender_test_helper_;
};

IN_PROC_BROWSER_TEST_F(TabUIHelperWithPrerenderingTest,
                       ShouldNotAffectTabUIHelperOnPrerendering) {
  const GURL initial_url = embedded_test_server()->GetURL("/empty.html");
  const GURL prerender_url =
      embedded_test_server()->GetURL("/favicon/title2_with_favicon.html");
  ASSERT_NE(ui_test_utils::NavigateToURL(browser(), initial_url), nullptr);

  TabUIHelper* const tab_ui_helper =
      TabUIHelper::From(browser()->tab_strip_model()->GetActiveTab());
  const std::u16string primary_title = tab_ui_helper->GetTitle();
  const ui::ImageModel primary_favicon = tab_ui_helper->GetFavicon();
  const bool primary_should_hide_throbber = tab_ui_helper->ShouldHideThrobber();

  // Set |create_by_session_restore_| to true to check if the value is changed
  // after prerendering. It should not be changed because DidStopLoading is not
  // called during the prerendering.
  tab_ui_helper->SetCreatedBySessionRestore(true);

  // Prerender to another site.
  prerender_test_helper().AddPrerender(prerender_url);

  // Check if the prerendering doesn't affect the returned values of
  // TabUIHelper.
  EXPECT_EQ(primary_title, tab_ui_helper->GetTitle());
  EXPECT_EQ(primary_favicon, tab_ui_helper->GetFavicon());
  EXPECT_EQ(primary_should_hide_throbber, tab_ui_helper->ShouldHideThrobber());
  // is_created_by_session_restore_for_testing should return true because
  // DidStopLoading is not called.
  EXPECT_TRUE(tab_ui_helper->is_created_by_session_restore_for_testing());

  // Activate the prerendered page.
  prerender_test_helper().NavigatePrimaryPage(prerender_url);

  // Check if new values are different from the previous primary values after
  // activating the prerendered page.
  EXPECT_NE(primary_title, tab_ui_helper->GetTitle());
  EXPECT_FALSE(primary_favicon == tab_ui_helper->GetFavicon());
  EXPECT_FALSE(tab_ui_helper->ShouldHideThrobber());
}
