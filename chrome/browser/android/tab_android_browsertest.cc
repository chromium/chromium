// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/tab_android.h"

#include <optional>
#include <ostream>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/android/flags/chrome_cached_flags.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using testing::ElementsAre;
using testing::IsEmpty;

enum class TabEvent {
  kDidActivate,
  kWillDeactivate,
  kDidBecomeVisible,
  kWillBecomeHidden,
};

// GoogleTest printer for human-readable assertion failures.
void PrintTo(TabEvent event, std::ostream* os) {
  switch (event) {
    case TabEvent::kDidActivate:
      *os << "kDidActivate";
      return;
    case TabEvent::kWillDeactivate:
      *os << "kWillDeactivate";
      return;
    case TabEvent::kDidBecomeVisible:
      *os << "kDidBecomeVisible";
      return;
    case TabEvent::kWillBecomeHidden:
      *os << "kWillBecomeHidden";
      return;
  }
}

class TabCallbackObserver {
 public:
  explicit TabCallbackObserver(tabs::TabInterface* tab)
      : tab_(CHECK_DEREF(tab)) {
    subscriptions_.push_back(tab_->RegisterDidActivate(base::BindRepeating(
        &TabCallbackObserver::OnDidActivate, base::Unretained(this))));
    subscriptions_.push_back(tab_->RegisterWillDeactivate(base::BindRepeating(
        &TabCallbackObserver::OnWillDeactivate, base::Unretained(this))));
    subscriptions_.push_back(tab_->RegisterDidBecomeVisible(base::BindRepeating(
        &TabCallbackObserver::OnDidBecomeVisible, base::Unretained(this))));
    subscriptions_.push_back(tab_->RegisterWillBecomeHidden(base::BindRepeating(
        &TabCallbackObserver::OnWillBecomeHidden, base::Unretained(this))));
  }

  TabCallbackObserver(const TabCallbackObserver&) = delete;
  TabCallbackObserver& operator=(const TabCallbackObserver&) = delete;

  ~TabCallbackObserver() { EXPECT_THAT(events_, IsEmpty()); }

  std::vector<TabEvent> TakeEvents() { return std::exchange(events_, {}); }

 private:
  void OnDidActivate(tabs::TabInterface* tab) {
    EXPECT_EQ(tab, &*tab_);
    events_.push_back(TabEvent::kDidActivate);
  }

  void OnWillDeactivate(tabs::TabInterface* tab) {
    EXPECT_EQ(tab, &*tab_);
    events_.push_back(TabEvent::kWillDeactivate);
  }

  void OnDidBecomeVisible(tabs::TabInterface* tab) {
    EXPECT_EQ(tab, &*tab_);
    ExpectVisible(tab);
    events_.push_back(TabEvent::kDidBecomeVisible);
  }

  void OnWillBecomeHidden(tabs::TabInterface* tab) {
    EXPECT_EQ(tab, &*tab_);
    ExpectVisible(tab);
    events_.push_back(TabEvent::kWillBecomeHidden);
  }

  static void ExpectVisible(tabs::TabInterface* tab) {
    EXPECT_TRUE(tab->IsVisible());
    ASSERT_TRUE(tab->GetContents());
    EXPECT_EQ(tab->GetContents()->GetVisibility(),
              content::Visibility::VISIBLE);
  }

  const raw_ref<tabs::TabInterface> tab_;
  std::vector<base::CallbackListSubscription> subscriptions_;
  std::vector<TabEvent> events_;
};

void ExpectTabState(tabs::TabInterface* tab,
                    bool is_activated,
                    bool is_visible) {
  EXPECT_EQ(tab->IsActivated(), is_activated);
  EXPECT_EQ(tab->IsVisible(), is_visible);
  ASSERT_TRUE(tab->GetContents());
  EXPECT_EQ(
      tab->GetContents()->GetVisibility(),
      is_visible ? content::Visibility::VISIBLE : content::Visibility::HIDDEN);
}

class TabAndroidBrowserTest : public AndroidBrowserTest {
 public:
  void SetUpOnMainThread() override {
    AndroidBrowserTest::SetUpOnMainThread();
    java_feature_.emplace(chrome::android::kEnableAndroidSplitView, true);
  }

  void TearDownOnMainThread() override {
    java_feature_.reset();
    AndroidBrowserTest::TearDownOnMainThread();
  }

 protected:
  tabs::TabInterface* OpenBlankTab() {
    return GetTabListInterface()->OpenTab(GURL("about:blank"), /*index=*/-1);
  }

  std::optional<split_tabs::SplitTabId> CreateSplit(tabs::TabInterface* tab_a,
                                                    tabs::TabInterface* tab_b) {
    const split_tabs::SplitTabVisualData visual_data(
        split_tabs::SplitTabLayout::kSideBySide, /*split_ratio=*/0.5);
    return GetTabListInterface()->CreateSplit(
        {tab_a->GetHandle(), tab_b->GetHandle()}, visual_data);
  }

 private:
  std::optional<chrome::android::ScopedJavaDrivenFeatureForTesting>
      java_feature_;
};

IN_PROC_BROWSER_TEST_F(
    TabAndroidBrowserTest,
    TabVisibilityAndActivationCallbacks_SwitchBetweenStandaloneTabAndSplitView) {
  // Arrange: Keep tab0 active and create a Split View on background tabs
  // (tab1, tab2).
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* tab0 = tab_list->GetTab(/*index=*/0);
  tabs::TabInterface* tab1 = OpenBlankTab();
  tabs::TabInterface* tab2 = OpenBlankTab();
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(tab2);
  tab_list->ActivateTab(tab0->GetHandle());
  ASSERT_TRUE(CreateSplit(tab1, tab2).has_value());

  ExpectTabState(tab0, /*is_activated=*/true, /*is_visible=*/true);
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/false);
  ExpectTabState(tab2, /*is_activated=*/false, /*is_visible=*/false);

  TabCallbackObserver tab0_obs(tab0);
  TabCallbackObserver tab1_obs(tab1);
  TabCallbackObserver tab2_obs(tab2);

  // Act 1: Switch from standalone tab0 to Split View (tab1, tab2) by
  // activating tab1. Both panes become visible, while only tab1 is activated.
  tab_list->ActivateTab(tab1->GetHandle());

  // Assert 1:
  EXPECT_THAT(tab0_obs.TakeEvents(), ElementsAre(TabEvent::kWillDeactivate,
                                                 TabEvent::kWillBecomeHidden));
  EXPECT_THAT(tab1_obs.TakeEvents(),
              ElementsAre(TabEvent::kDidBecomeVisible, TabEvent::kDidActivate));
  EXPECT_THAT(tab2_obs.TakeEvents(), ElementsAre(TabEvent::kDidBecomeVisible));
  ExpectTabState(tab0, /*is_activated=*/false, /*is_visible=*/false);
  ExpectTabState(tab1, /*is_activated=*/true, /*is_visible=*/true);
  ExpectTabState(tab2, /*is_activated=*/false, /*is_visible=*/true);

  // Act 2: Switch from Split View (tab1, tab2) back to standalone tab0. Both
  // panes become hidden, while only tab1 is deactivated.
  tab_list->ActivateTab(tab0->GetHandle());

  // Assert 2:
  EXPECT_THAT(tab0_obs.TakeEvents(),
              ElementsAre(TabEvent::kDidBecomeVisible, TabEvent::kDidActivate));
  EXPECT_THAT(tab1_obs.TakeEvents(), ElementsAre(TabEvent::kWillDeactivate,
                                                 TabEvent::kWillBecomeHidden));
  EXPECT_THAT(tab2_obs.TakeEvents(), ElementsAre(TabEvent::kWillBecomeHidden));
  ExpectTabState(tab0, /*is_activated=*/true, /*is_visible=*/true);
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/false);
  ExpectTabState(tab2, /*is_activated=*/false, /*is_visible=*/false);
}

IN_PROC_BROWSER_TEST_F(
    TabAndroidBrowserTest,
    TabVisibilityAndActivationCallbacks_SwitchFocusInsideSplitView) {
  // Arrange: Create an active Split View on (tab0, tab1) with tab0 active.
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* tab0 = tab_list->GetTab(/*index=*/0);
  tabs::TabInterface* tab1 = OpenBlankTab();
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);
  tab_list->ActivateTab(tab0->GetHandle());
  ASSERT_TRUE(CreateSplit(tab0, tab1).has_value());

  ExpectTabState(tab0, /*is_activated=*/true, /*is_visible=*/true);
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/true);

  TabCallbackObserver tab0_obs(tab0);
  TabCallbackObserver tab1_obs(tab1);

  // Act: Switch focus within Split View from tab0 to tab1. Only activation
  // callbacks fire; neither pane becomes hidden or re-shown.
  tab_list->ActivateTab(tab1->GetHandle());

  // Assert:
  EXPECT_THAT(tab0_obs.TakeEvents(), ElementsAre(TabEvent::kWillDeactivate));
  EXPECT_THAT(tab1_obs.TakeEvents(), ElementsAre(TabEvent::kDidActivate));
  ExpectTabState(tab0, /*is_activated=*/false, /*is_visible=*/true);
  ExpectTabState(tab1, /*is_activated=*/true, /*is_visible=*/true);
}

IN_PROC_BROWSER_TEST_F(
    TabAndroidBrowserTest,
    TabVisibilityAndActivationCallbacks_CreateSplitAndUnsplit) {
  // Arrange: Keep tab0 active and tab1, tab2 hidden in the background.
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);

  tabs::TabInterface* tab0 = tab_list->GetTab(/*index=*/0);
  tabs::TabInterface* tab1 = OpenBlankTab();
  tabs::TabInterface* tab2 = OpenBlankTab();
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(tab2);
  tab_list->ActivateTab(tab0->GetHandle());

  ExpectTabState(tab0, /*is_activated=*/true, /*is_visible=*/true);
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/false);
  ExpectTabState(tab2, /*is_activated=*/false, /*is_visible=*/false);

  TabCallbackObserver tab0_obs(tab0);
  TabCallbackObserver tab1_obs(tab1);
  TabCallbackObserver tab2_obs(tab2);

  // Act 1: Create and unsplit a Split View on inactive tabs (tab1, tab2). No
  // visibility or activation callbacks fire on any tab.
  std::optional<split_tabs::SplitTabId> bg_split_id = CreateSplit(tab1, tab2);
  ASSERT_TRUE(bg_split_id.has_value());
  EXPECT_THAT(tab0_obs.TakeEvents(), IsEmpty());
  EXPECT_THAT(tab1_obs.TakeEvents(), IsEmpty());
  EXPECT_THAT(tab2_obs.TakeEvents(), IsEmpty());
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/false);
  ExpectTabState(tab2, /*is_activated=*/false, /*is_visible=*/false);

  tab_list->Unsplit(*bg_split_id);
  EXPECT_THAT(tab0_obs.TakeEvents(), IsEmpty());
  EXPECT_THAT(tab1_obs.TakeEvents(), IsEmpty());
  EXPECT_THAT(tab2_obs.TakeEvents(), IsEmpty());
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/false);
  ExpectTabState(tab2, /*is_activated=*/false, /*is_visible=*/false);

  // Act 2: Create a Split View on active tab0 with tab1. Partner tab1
  // becomes visible without activation callbacks on either tab.
  std::optional<split_tabs::SplitTabId> fg_split_id = CreateSplit(tab0, tab1);
  ASSERT_TRUE(fg_split_id.has_value());
  EXPECT_THAT(tab0_obs.TakeEvents(), IsEmpty());
  EXPECT_THAT(tab1_obs.TakeEvents(), ElementsAre(TabEvent::kDidBecomeVisible));
  EXPECT_THAT(tab2_obs.TakeEvents(), IsEmpty());
  ExpectTabState(tab0, /*is_activated=*/true, /*is_visible=*/true);
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/true);

  // Act 3: Unsplit while tab0 stays active. Ex-partner tab1 becomes hidden
  // without deactivation callbacks on either tab.
  tab_list->Unsplit(*fg_split_id);
  EXPECT_THAT(tab0_obs.TakeEvents(), IsEmpty());
  EXPECT_THAT(tab1_obs.TakeEvents(), ElementsAre(TabEvent::kWillBecomeHidden));
  EXPECT_THAT(tab2_obs.TakeEvents(), IsEmpty());
  ExpectTabState(tab0, /*is_activated=*/true, /*is_visible=*/true);
  ExpectTabState(tab1, /*is_activated=*/false, /*is_visible=*/false);
}

}  // namespace
