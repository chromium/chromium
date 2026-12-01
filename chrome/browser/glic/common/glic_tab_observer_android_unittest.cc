// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/common/glic_tab_observer.h"

#include <memory>
#include <vector>

#include "base/test/mock_callback.h"
#include "chrome/browser/glic/common/glic_tab_observer_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;
using testing::Invoke;
using testing::VariantWith;

class GlicTabObserverAndroidTest : public ChromeRenderViewHostTestHarness {
 public:
  GlicTabObserverAndroidTest() = default;
};

TEST_F(GlicTabObserverAndroidTest, TabAdditionNotifiesObserver) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  TabAndroid* existing_tab = tab_model.AddEmptyTab(
      0, /*select=*/true, TabModel::TabLaunchType::FROM_CHROME_UI);
  GlicTabObserverAndroid observer(profile(), mock_callback.Get());

  EXPECT_CALL(mock_callback, Run(_))
      .WillOnce([existing_tab](const GlicTabEvent& event) {
        ASSERT_TRUE(std::holds_alternative<TabCreationEvent>(event));
        const auto& creation_event = std::get<TabCreationEvent>(event);
        EXPECT_NE(nullptr, creation_event.new_tab);
        EXPECT_EQ(existing_tab, creation_event.old_tab);
        EXPECT_EQ(TabCreationType::kUserInitiated,
                  creation_event.creation_type);
      });

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  tab_model.AddTabFromWebContents(
      std::move(web_contents), 0, false,
      TabModel::TabLaunchType::FROM_RECENT_TABS_FOREGROUND);
}

TEST_F(GlicTabObserverAndroidTest, TabSelectionNotifiesObserver) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  GlicTabObserverAndroid observer(profile(), mock_callback.Get());

  // Add two tabs.
  std::unique_ptr<content::WebContents> web_contents1 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  TabAndroid* tab1 =
      tab_model.AddTabFromWebContents(std::move(web_contents1), 0, true,
                                      TabModel::TabLaunchType::FROM_CHROME_UI);

  std::unique_ptr<content::WebContents> web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  tab_model.AddTabFromWebContents(std::move(web_contents2), 1, false,
                                  TabModel::TabLaunchType::FROM_CHROME_UI);

  EXPECT_CALL(mock_callback, Run(_)).WillOnce([&](const GlicTabEvent& event) {
    ASSERT_TRUE(std::holds_alternative<TabActivationEvent>(event));
    const auto& activation_event = std::get<TabActivationEvent>(event);
    EXPECT_NE(nullptr, activation_event.new_active_tab);
    EXPECT_EQ(tab1, activation_event.old_active_tab);
  });

  tab_model.SetActiveIndex(1);
}

TEST_F(GlicTabObserverAndroidTest,
       ClosingAllTabsAndOpeningANewOneNotifiesObserver) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  GlicTabObserverAndroid observer(profile(), mock_callback.Get());

  std::unique_ptr<content::WebContents> web_contents1 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  // Add a tab
  TabAndroid* tab1 =
      tab_model.AddTabFromWebContents(std::move(web_contents1), 0, true,
                                      TabModel::TabLaunchType::FROM_CHROME_UI);

  // Close the tab, now there are no tabs in the model.
  tab_model.CloseTabAt(0);

  std::unique_ptr<content::WebContents> web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContents* web_contents2_ptr = web_contents2.get();
  EXPECT_CALL(mock_callback, Run(VariantWith<TabCreationEvent>(_)));
  // After opening a new tab we expect a TabActivationEvent that doesn't point
  // to the previous tab.
  EXPECT_CALL(mock_callback, Run(VariantWith<TabActivationEvent>(_)))
      .WillOnce([&](const GlicTabEvent& event) {
        ASSERT_TRUE(std::holds_alternative<TabActivationEvent>(event));
        const auto& activation_event = std::get<TabActivationEvent>(event);
        EXPECT_EQ(web_contents2_ptr,
                  activation_event.new_active_tab->GetContents());
        EXPECT_NE(tab1, activation_event.old_active_tab);
      });

  // Open a new tab
  tab_model.AddTabFromWebContents(std::move(web_contents2), 0, true,
                                  TabModel::TabLaunchType::FROM_CHROME_UI);
}

TEST_F(GlicTabObserverAndroidTest, TabRemovalNotifiesObserver) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  GlicTabObserverAndroid observer(profile(), mock_callback.Get());

  // Add a tab.
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  tab_model.AddTabFromWebContents(std::move(web_contents), 0, true,
                                  TabModel::TabLaunchType::FROM_CHROME_UI);

  EXPECT_CALL(mock_callback, Run(_)).WillOnce([](const GlicTabEvent& event) {
    ASSERT_TRUE(std::holds_alternative<TabMutationEvent>(event));
  });

  tab_model.CloseTabAt(0);
}

TEST_F(GlicTabObserverAndroidTest, TabClosureCommittedCleansUpObservation) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  auto observer =
      std::make_unique<GlicTabObserverAndroid>(profile(), mock_callback.Get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  TabAndroid* tab =
      tab_model.AddTabFromWebContents(std::move(web_contents), 0, true,
                                      TabModel::TabLaunchType::FROM_CHROME_UI);

  EXPECT_CALL(mock_callback, Run(VariantWith<TabMutationEvent>(_)));
  observer->TabClosureCommitted(tab);

  // Destroying observer should not attempt to remove observation from the tab
  // or crash if the tab was deleted.
  observer.reset();
}

TEST_F(GlicTabObserverAndroidTest, TabWillDetachCleansUpObservation) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  auto observer =
      std::make_unique<GlicTabObserverAndroid>(profile(), mock_callback.Get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  TabAndroid* tab =
      tab_model.AddTabFromWebContents(std::move(web_contents), 0, true,
                                      TabModel::TabLaunchType::FROM_CHROME_UI);

  tab->SendWillDetachUpdate(
      static_cast<int32_t>(tabs::TabInterface::DetachReason::kDelete));

  // Destroying observer should safely clean up without accessing detached tab.
  observer.reset();
}

TEST_F(GlicTabObserverAndroidTest, TabModelDestroyedCleansUpObservation) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  auto tab_model = std::make_unique<OwningTestTabModel>(profile());
  auto observer =
      std::make_unique<GlicTabObserverAndroid>(profile(), mock_callback.Get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  tab_model->AddTabFromWebContents(std::move(web_contents), 0, true,
                                   TabModel::TabLaunchType::FROM_CHROME_UI);

  observer->OnTabModelDestroyed(*tab_model);
  tab_model.reset();
  observer.reset();
}

TEST_F(GlicTabObserverAndroidTest, FromAutoToplevelIsUnknown) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  TabAndroid* existing_tab = tab_model.AddEmptyTab(
      0, /*select=*/true, TabModel::TabLaunchType::FROM_CHROME_UI);
  GlicTabObserverAndroid observer(profile(), mock_callback.Get());

  EXPECT_CALL(mock_callback, Run(_))
      .WillOnce([existing_tab](const GlicTabEvent& event) {
        ASSERT_TRUE(std::holds_alternative<TabCreationEvent>(event));
        const auto& creation_event = std::get<TabCreationEvent>(event);
        EXPECT_NE(nullptr, creation_event.new_tab);
        EXPECT_EQ(existing_tab, creation_event.old_tab);
        EXPECT_EQ(TabCreationType::kUnknown, creation_event.creation_type);
      });

  // Prod (`browser_navigator_android.cc`) adds the tab to TabModel before
  // starting the navigation, so `DidAddTab()` runs on an empty WebContents.
  std::unique_ptr<content::WebContents> auto_toplevel_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  tab_model.AddTabFromWebContents(std::move(auto_toplevel_contents), 0, false,
                                  TabModel::TabLaunchType::FROM_AUTO_TOPLEVEL);
}

TEST_F(GlicTabObserverAndroidTest,
       UserInitiatedLaunchTypesAndUndoAreUserInitiated) {
  base::MockCallback<GlicTabObserver::EventCallback> mock_callback;
  OwningTestTabModel tab_model(profile());
  TabAndroid* existing_tab = tab_model.AddEmptyTab(
      0, /*select=*/true, TabModel::TabLaunchType::FROM_CHROME_UI);
  GlicTabObserverAndroid observer(profile(), mock_callback.Get());

  EXPECT_CALL(mock_callback, Run(_))
      .Times(6)
      .WillRepeatedly([existing_tab](const GlicTabEvent& event) {
        ASSERT_TRUE(std::holds_alternative<TabCreationEvent>(event));
        const auto& creation_event = std::get<TabCreationEvent>(event);
        EXPECT_NE(nullptr, creation_event.new_tab);
        EXPECT_NE(existing_tab, creation_event.new_tab);
        EXPECT_EQ(existing_tab, creation_event.old_tab);
        EXPECT_EQ(TabCreationType::kUserInitiated,
                  creation_event.creation_type);
      });

  static constexpr TabModel::TabLaunchType kUserInitiatedTypes[] = {
      TabModel::TabLaunchType::FROM_CHROME_UI,
      TabModel::TabLaunchType::FROM_TAB_GROUP_UI,
      TabModel::TabLaunchType::FROM_UNDO_CLOSURE,
  };
  std::vector<TabAndroid*> added_tabs;
  int index = 0;
  for (TabModel::TabLaunchType launch_type : kUserInitiatedTypes) {
    std::unique_ptr<content::WebContents> contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    added_tabs.push_back(tab_model.AddTabFromWebContents(
        std::move(contents), index++, false, launch_type));
  }

  // Undo-closure notifications via TabClosureUndone() and OnTabCloseUndone()
  // also emit kUserInitiated for tabs distinct from `old_tab`.
  ASSERT_EQ(3u, added_tabs.size());
  observer.TabClosureUndone(added_tabs[0]);
  observer.OnTabCloseUndone({added_tabs[1], added_tabs[2]});
}
