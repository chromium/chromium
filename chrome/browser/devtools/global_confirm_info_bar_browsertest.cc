// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/global_confirm_info_bar.h"

#include <algorithm>
#include <utility>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/infobars/core/infobar_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/test/base/android/android_ui_test_utils.h"
#else
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#endif

namespace {

class TestConfirmInfoBarDelegate : public ConfirmInfoBarDelegate {
 public:
  TestConfirmInfoBarDelegate() = default;

  TestConfirmInfoBarDelegate(const TestConfirmInfoBarDelegate&) = delete;
  TestConfirmInfoBarDelegate& operator=(const TestConfirmInfoBarDelegate&) =
      delete;

  ~TestConfirmInfoBarDelegate() override = default;

  InfoBarIdentifier GetIdentifier() const override { return TEST_INFOBAR; }

  std::u16string GetMessageText() const override {
    return u"GlobalConfirmInfoBar browser tests delegate.";
  }
};

class GlobalConfirmInfoBarTest : public PlatformBrowserTest {
 public:
  GlobalConfirmInfoBarTest() = default;

  GlobalConfirmInfoBarTest(const GlobalConfirmInfoBarTest&) = delete;
  GlobalConfirmInfoBarTest& operator=(const GlobalConfirmInfoBarTest&) = delete;

  ~GlobalConfirmInfoBarTest() override = default;

 protected:
  infobars::ContentInfoBarManager* GetInfoBarManagerFromTabIndex(
      int tab_index) {
    return infobars::ContentInfoBarManager::FromWebContents(
        chrome_test_utils::GetWebContentsAt(this, tab_index));
  }

  static infobars::InfoBar* FindInfoBarForDelegate(
      infobars::ContentInfoBarManager* infobar_manager,
      infobars::InfoBarDelegate* delegate) {
    auto it = std::ranges::find_if(
        infobar_manager->infobars(), [delegate](infobars::InfoBar* infobar) {
          return infobar->delegate()->EqualsDelegate(delegate);
        });
    return it != infobar_manager->infobars().end() ? *it : nullptr;
  }

  static bool HasInfoBarForDelegate(
      infobars::ContentInfoBarManager* infobar_manager,
      infobars::InfoBarDelegate* delegate) {
    return FindInfoBarForDelegate(infobar_manager, delegate) != nullptr;
  }

  static bool HasTestInfoBar(infobars::ContentInfoBarManager* infobar_manager) {
    return std::ranges::any_of(infobar_manager->infobars(),
                               [](infobars::InfoBar* infobar) {
                                 return infobar->delegate()->GetIdentifier() ==
                                        infobars::InfoBarDelegate::TEST_INFOBAR;
                               });
  }

#if BUILDFLAG(IS_ANDROID)
  // Adds an additional tab.
  void AddTab() {
    android_ui_test_utils::OpenUrlInNewTab(
        GetProfile(), chrome_test_utils::GetActiveWebContents(this),
        GURL("chrome://blank/"));
  }

  // Returns the number of tabs in the current window.
  int GetTabCount() {
    int count = -1;
    TabModelList::ForEachAll([&count](TabModel* model) {
      if (model->IsActiveModel()) {
        count = model->GetTabCount();
        return false;
      }
      return true;
    });
    CHECK_GE(count, 0) << "No active TabModel?";
    return count;
  }
#else
  // Adds an additional tab.
  void AddTab() {
    ASSERT_FALSE(
        AddTabAtIndex(0, GURL("chrome://blank/"), ui::PAGE_TRANSITION_LINK));
  }

  // Returns the number of tabs in the current window.
  int GetTabCount() { return browser()->tab_strip_model()->count(); }
#endif  // BUILDFLAG(IS_ANDROID)
};

}  // namespace

IN_PROC_BROWSER_TEST_F(GlobalConfirmInfoBarTest, UserInteraction) {
  AddTab();
  ASSERT_EQ(2, GetTabCount());

  // Make sure each tab has no info bars.
  for (int i = 0; i < GetTabCount(); i++) {
    EXPECT_EQ(0u, GetInfoBarManagerFromTabIndex(i)->infobars().size());
  }

  auto delegate = std::make_unique<TestConfirmInfoBarDelegate>();
  TestConfirmInfoBarDelegate* delegate_ptr = delegate.get();

  GlobalConfirmInfoBar::Show(std::move(delegate));

  // Verify that the info bar is shown on each tab.
  for (int i = 0; i < GetTabCount(); i++) {
    infobars::ContentInfoBarManager* infobar_manager =
        GetInfoBarManagerFromTabIndex(i);
    ASSERT_EQ(1u, infobar_manager->infobars().size());
    EXPECT_TRUE(infobar_manager->infobars()[0]->delegate()->EqualsDelegate(
        delegate_ptr));
  }

  // Close the GlobalConfirmInfoBar by simulating an interaction with the info
  // bar on one of the tabs. In this case, the first tab is picked.
  infobars::InfoBar* first_tab_infobar =
      GetInfoBarManagerFromTabIndex(0)->infobars()[0];
  EXPECT_TRUE(
      first_tab_infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());

  // Usually, clicking the button makes the info bar close itself if Accept()
  // returns true. In our case, since we interacted with the info bar delegate
  // directly, the info bar must be removed manually.
  first_tab_infobar->RemoveSelf();

  for (int i = 0; i < GetTabCount(); i++) {
    EXPECT_EQ(0u, GetInfoBarManagerFromTabIndex(i)->infobars().size());
  }
}

IN_PROC_BROWSER_TEST_F(GlobalConfirmInfoBarTest, CreateAndCloseInfobar) {
  ASSERT_EQ(1, GetTabCount());
  infobars::ContentInfoBarManager* infobar_manager =
      GetInfoBarManagerFromTabIndex(0);

  // Make sure the tab has no info bar.
  EXPECT_EQ(0u, infobar_manager->infobars().size());

  auto delegate = std::make_unique<TestConfirmInfoBarDelegate>();
  TestConfirmInfoBarDelegate* delegate_ptr = delegate.get();

  GlobalConfirmInfoBar* infobar =
      GlobalConfirmInfoBar::Show(std::move(delegate));

  // Verify that the info bar is shown.
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  auto* test_infobar = infobar_manager->infobars()[0]->delegate();
  EXPECT_TRUE(test_infobar->EqualsDelegate(delegate_ptr));
  EXPECT_TRUE(test_infobar->IsCloseable());

  // Close the infobar and make sure that the tab has no info bar.
  infobar->Close();
  EXPECT_EQ(0u, infobar_manager->infobars().size());
}

class NonDefaultTestConfirmInfoBarDelegate : public TestConfirmInfoBarDelegate {
 public:
  NonDefaultTestConfirmInfoBarDelegate() = default;

  NonDefaultTestConfirmInfoBarDelegate(
      const NonDefaultTestConfirmInfoBarDelegate&) = delete;
  NonDefaultTestConfirmInfoBarDelegate& operator=(
      const NonDefaultTestConfirmInfoBarDelegate&) = delete;

  ~NonDefaultTestConfirmInfoBarDelegate() override = default;

  bool IsCloseable() const override { return false; }
  bool ShouldAnimate() const override { return false; }
  bool ShouldExpire(const NavigationDetails& details) const override {
    return false;
  }
};

IN_PROC_BROWSER_TEST_F(GlobalConfirmInfoBarTest,
                       VerifyInfobarNonDefaultProperties) {
  ASSERT_EQ(1, GetTabCount());
  infobars::ContentInfoBarManager* infobar_manager =
      GetInfoBarManagerFromTabIndex(0);

  // Make sure the tab has no info bar.
  EXPECT_EQ(0u, infobar_manager->infobars().size());

  auto delegate = std::make_unique<NonDefaultTestConfirmInfoBarDelegate>();
  NonDefaultTestConfirmInfoBarDelegate* delegate_ptr = delegate.get();

  GlobalConfirmInfoBar::Show(std::move(delegate));

  // Verify that the info bar is shown.
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  auto* test_infobar = infobar_manager->infobars()[0]->delegate();
  EXPECT_TRUE(test_infobar->EqualsDelegate(delegate_ptr));

  EXPECT_FALSE(test_infobar->IsCloseable());
  EXPECT_FALSE(test_infobar->ShouldAnimate());

  infobars::InfoBarDelegate::NavigationDetails nav_details{};
  nav_details.entry_id = 1;
  nav_details.is_navigation_to_different_page = true;
  nav_details.did_replace_entry = false;
  nav_details.is_reload = true;
  EXPECT_FALSE(test_infobar->ShouldExpire(nav_details));
}

class TestConfirmInfoBarDelegateWithLink : public TestConfirmInfoBarDelegate {
 public:
  TestConfirmInfoBarDelegateWithLink() = default;

  TestConfirmInfoBarDelegateWithLink(
      const TestConfirmInfoBarDelegateWithLink&) = delete;
  TestConfirmInfoBarDelegateWithLink& operator=(
      const TestConfirmInfoBarDelegateWithLink&) = delete;

  ~TestConfirmInfoBarDelegateWithLink() override = default;

  std::u16string GetLinkText() const override { return u"Test"; }
  GURL GetLinkURL() const override { return GURL("about:blank"); }
};

// Verifies that clicking a link in a global infobar does not crash. Regression
// test for http://crbug.com/40881161.
IN_PROC_BROWSER_TEST_F(GlobalConfirmInfoBarTest, ClickLink) {
  // Show an infobar with a link.
  ASSERT_EQ(1, GetTabCount());
  GlobalConfirmInfoBar::Show(
      std::make_unique<TestConfirmInfoBarDelegateWithLink>());

  // Simulate clicking the link on the infobar.
  infobars::InfoBar* first_tab_infobar =
      GetInfoBarManagerFromTabIndex(0)->infobars()[0];
  EXPECT_FALSE(first_tab_infobar->delegate()->LinkClicked(
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab));

  // This should have opened a new tab.
  ASSERT_EQ(2, GetTabCount());
}

// Regression test for crbug.com/592776150: verifies that a GlobalConfirmInfoBar
// whose delegate returns false from ShouldExpire() persists across navigations.
IN_PROC_BROWSER_TEST_F(GlobalConfirmInfoBarTest,
                       PersistsAcrossNavigationWhenShouldExpireReturnsFalse) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_EQ(1, GetTabCount());

  content::WebContents* web_contents =
      chrome_test_utils::GetWebContentsAt(this, 0);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/title1.html")));

  infobars::ContentInfoBarManager* infobar_manager =
      GetInfoBarManagerFromTabIndex(0);
  ASSERT_FALSE(HasTestInfoBar(infobar_manager));

  auto delegate = std::make_unique<NonDefaultTestConfirmInfoBarDelegate>();
  NonDefaultTestConfirmInfoBarDelegate* delegate_ptr = delegate.get();
  GlobalConfirmInfoBar* infobar =
      GlobalConfirmInfoBar::Show(std::move(delegate));

  ASSERT_TRUE(HasInfoBarForDelegate(infobar_manager, delegate_ptr));

  // Navigate to a different page; the non-expiring infobar should stay visible.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/title2.html")));
  EXPECT_TRUE(HasInfoBarForDelegate(infobar_manager, delegate_ptr));

  infobar->Close();
  EXPECT_FALSE(HasTestInfoBar(infobar_manager));
}

// Verifies that a GlobalConfirmInfoBar whose delegate uses the default
// ShouldExpire() behavior is dismissed upon navigating to a different page.
IN_PROC_BROWSER_TEST_F(GlobalConfirmInfoBarTest, ExpiresOnNavigationByDefault) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_EQ(1, GetTabCount());

  content::WebContents* web_contents =
      chrome_test_utils::GetWebContentsAt(this, 0);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/title1.html")));

  infobars::ContentInfoBarManager* infobar_manager =
      GetInfoBarManagerFromTabIndex(0);
  ASSERT_FALSE(HasTestInfoBar(infobar_manager));

  auto delegate = std::make_unique<TestConfirmInfoBarDelegate>();
  TestConfirmInfoBarDelegate* delegate_ptr = delegate.get();
  GlobalConfirmInfoBar* infobar =
      GlobalConfirmInfoBar::Show(std::move(delegate));

  infobars::InfoBar* shown_infobar =
      FindInfoBarForDelegate(infobar_manager, delegate_ptr);
  ASSERT_TRUE(shown_infobar);

  // A non-reload navigation with the same entry ID as when the infobar was
  // added must not expire it (verifies per-tab `nav_entry_id_` tracking on
  // DelegateProxy).
  infobars::InfoBarDelegate::NavigationDetails same_entry_details{};
  same_entry_details.entry_id =
      static_cast<infobars::InfoBarManager*>(infobar_manager)
          ->GetActiveEntryID();
  same_entry_details.is_navigation_to_different_page = true;
  same_entry_details.did_replace_entry = false;
  same_entry_details.is_reload = false;
  EXPECT_FALSE(shown_infobar->delegate()->ShouldExpire(same_entry_details));

  // Navigate to a different page; the default infobar should expire.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/title2.html")));
  EXPECT_FALSE(HasInfoBarForDelegate(infobar_manager, delegate_ptr));

  infobar->Close();
}
