// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_content_proxy.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_util.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"

namespace {

bool IsActorTaskSidePanelShowing(BrowserWindowInterface* browser) {
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  return side_panel_ui && side_panel_ui->IsSidePanelEntryShowing(
                              SidePanelEntryKey(SidePanelEntryId::kActorTask));
}

}  // namespace

class ActorTaskSidePanelBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelBrowserTest() {
    features_.InitAndEnableFeature(features::kActorTaskUi);
  }
  ~ActorTaskSidePanelBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, ShowAndClose) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);

  // The entry is not showing until the page has loaded and called `ShowUI()`.
  coordinator->Show();
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser()));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));

  coordinator->Close();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !IsActorTaskSidePanelShowing(browser()); }));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest,
                       CloseDoesNotCloseOtherPanel) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel_ui);
  side_panel_ui->SetNoDelaysForTesting(true);
  side_panel_ui->DisableAnimationsForTesting();

  const SidePanelEntryKey reading_list_key(SidePanelEntryId::kReadingList);
  side_panel_ui->Show(SidePanelEntryId::kReadingList);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(reading_list_key);
  }));

  coordinator->Close();
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(reading_list_key));
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser()));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest,
                       CloseWhileLoadingCancelsShow) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel_ui);
  SidePanelEntry* entry = SidePanelRegistry::From(browser())->GetEntryForKey(
      SidePanelEntryKey(SidePanelEntryId::kActorTask));
  ASSERT_TRUE(entry);

  coordinator->Show();
  ASSERT_EQ(side_panel_ui->GetLoadingEntryForTesting(), entry);
  SidePanelContentProxy* content_proxy =
      SidePanelUtil::GetSidePanelContentProxy(entry->CachedView().get());

  coordinator->Close();
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);

  // The panel stays closed after the page calls `ShowUI()`.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return content_proxy->IsAvailable(); }));
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, ShowFromAction) {
  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionSidePanelShowActorTask,
      BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  action_item->InvokeAction();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, NotAvailableInIncognito) {
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  Profile* incognito_profile = incognito_browser->GetProfile();
  ASSERT_TRUE(incognito_profile->IsOffTheRecord());

  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(incognito_browser), nullptr);
  EXPECT_FALSE(ActorTaskSidePanelCoordinator::IsSupported(incognito_profile));
  EXPECT_FALSE(ActorTaskSidePanelUIConfig().IsWebUIEnabled(incognito_profile));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, NotAvailableInPopup) {
  BrowserWindowInterface* popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());

  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(popup_browser), nullptr);
}

class ActorTaskSidePanelDisabledBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelDisabledBrowserTest() {
    features_.InitAndDisableFeature(features::kActorTaskUi);
  }
  ~ActorTaskSidePanelDisabledBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelDisabledBrowserTest,
                       NotAvailableWhenFeatureDisabled) {
  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(browser()), nullptr);
}

// TODO(crbug.com/451876195): WebUI browser tests are disabled on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
class ActorTaskSidePanelWebUIBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelWebUIBrowserTest() {
    features_.InitWithFeatures({features::kActorTaskUi, features::kWebium}, {});
  }
  ~ActorTaskSidePanelWebUIBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelWebUIBrowserTest,
                       NotAvailableInWebUIBrowser) {
  EXPECT_FALSE(
      ActorTaskSidePanelCoordinator::IsSupported(browser()->GetProfile()));
  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(browser()), nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Showing the panel with WebUIPinnedToolbarActions enabled CHECKs on an
// unsupported pinned action unless the entry calls
// `set_should_show_ephemerally_in_toolbar(false)`.
class ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest
    : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest() {
    features_.InitWithFeatures({features::kActorTaskUi, features::kInitialWebUI,
                                features::kWebUIPinnedToolbarActions},
                               {});
  }
  ~ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest,
                       Show) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);

  coordinator->Show();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));
}
