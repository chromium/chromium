// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/android_info.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_test_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_post_rearchitecture.h"
#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/side_panel/test/android/side_panel_android_browser_test_base.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_tasks/public/features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "url/gurl.h"

namespace contextual_tasks {

// Browser tests for ContextualTasksPanelHostDesktopAndroid, post-rearchitecture
// toolbar WebUI loading, and ContextualTasksEligibilityManager on Android
// Desktop (emulator CI and Cuttlefish VMs).
class ContextualTasksPanelHostDesktopAndroidBrowserTest
    : public SidePanelAndroidBrowserTestBase {
 public:
  ContextualTasksPanelHostDesktopAndroidBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {
            chrome::android::kTabBottomSheet,
            kContextualTasks,
            kContextualTasksSidePanel,
            kContextualTasksRearchitecture,
            kContextualTasksSidePanelRearchitecture,
            kContextualTasksForceEntryPointEligibility,
        },
        /*disabled_features=*/{});
  }
  ~ContextualTasksPanelHostDesktopAndroidBrowserTest() override = default;

  void SetUp() override {
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "ContextualTasksPanelHostDesktopAndroidBrowserTest "
                      "requires Android S+";
    }
    SKIP_IF_CONTEXTUAL_TASKS_UNSUPPORTED();
    SidePanelAndroidBrowserTestBase::SetUp();
  }

 protected:
  tabs::TabInterface* WaitForActiveTabWithWindow() {
    TabListInterface* tab_list = GetTabListInterface();
    if (!tab_list) {
      return nullptr;
    }
    tabs::TabInterface* active_tab = tab_list->GetActiveTab();
    if (!active_tab) {
      return nullptr;
    }
    if (!base::test::RunUntil([active_tab]() {
          return active_tab->GetContents() != nullptr &&
                 active_tab->GetContents()->GetTopLevelNativeWindow() !=
                     nullptr;
        })) {
      return nullptr;
    }
    return active_tab;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksPanelHostDesktopAndroidBrowserTest,
                       EligibilityManagerForceEligibleWithoutLiveSignIn) {
  ContextualTasksEligibilityManager* eligibility_manager =
      ContextualTasksEligibilityManager::GetForProfile(GetProfile());
  ASSERT_NE(eligibility_manager, nullptr);
  EXPECT_TRUE(EntryPointEligibilityManager::IsEligible(GetProfile()));
  EXPECT_TRUE(eligibility_manager->IsSidePanelAvailable());
}

// Regression test for ContextualTasksPanelHostDesktopAndroid::CreateView():
// opening the registered kContextualTasks side panel entry directly before
// SetWebContents() has created CoBrowseViews must lazily create CoBrowseViews
// rather than returning nullptr and crashing SidePanelEntryWaiter.
IN_PROC_BROWSER_TEST_F(ContextualTasksPanelHostDesktopAndroidBrowserTest,
                       CreateViewCreatesCoBrowseViewsWhenBridgeAlreadyExists) {
  tabs::TabInterface* active_tab = WaitForActiveTabWithWindow();
  ASSERT_NE(active_tab, nullptr);
  BrowserWindowInterface* browser_window =
      active_tab->GetBrowserWindowInterface();
  ASSERT_NE(browser_window, nullptr);

  SidePanelUI* side_panel_ui = SidePanelUI::From(browser_window);
  ASSERT_NE(side_panel_ui, nullptr);
  base::ScopedClosureRunner cleanup(base::BindOnce(
      [](SidePanelUI* ui) {
        ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                  /*suppress_animations=*/true);
      },
      side_panel_ui));

  const SidePanelEntryKey key(SidePanelEntryId::kContextualTasks);
  side_panel_ui->Show(key, SidePanelOpenTrigger::kContextualTasks,
                      /*suppress_animations=*/true);

  ASSERT_TRUE(base::test::RunUntil([side_panel_ui, key]() {
    return side_panel_ui->IsSidePanelEntryShowing(key);
  }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPanelHostDesktopAndroidBrowserTest,
                       HostOpensSidePanelViaController) {
  tabs::TabInterface* active_tab = WaitForActiveTabWithWindow();
  ASSERT_NE(active_tab, nullptr);
  BrowserWindowInterface* browser_window =
      active_tab->GetBrowserWindowInterface();
  ASSERT_NE(browser_window, nullptr);

  ContextualTasksPanelController* controller =
      ContextualTasksPanelController::From(browser_window);
  ASSERT_NE(controller, nullptr);
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &ContextualTasksPanelController::Close, base::Unretained(controller)));

  controller->Show(/*transition_from_tab=*/false,
                   omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
                   /*use_no_animation=*/true);

  ASSERT_TRUE(base::test::RunUntil([controller]() {
    content::WebContents* wc = controller->GetActiveWebContents();
    return controller->IsPanelOpenForContextualTask() && wc != nullptr &&
           wc->GetTopLevelNativeWindow() != nullptr;
  }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPanelHostDesktopAndroidBrowserTest,
                       PostRearchitectureToolbarWebUiLoads) {
  tabs::TabInterface* active_tab = WaitForActiveTabWithWindow();
  ASSERT_NE(active_tab, nullptr);

  const GURL toolbar_url(chrome::kChromeUIContextualTasksToolbarURL);
  ASSERT_TRUE(content::NavigateToURL(active_tab->GetContents(), toolbar_url));
  content::WebUI* web_ui = active_tab->GetContents()->GetWebUI();
  ASSERT_NE(web_ui, nullptr);
  ASSERT_NE(web_ui->GetController(), nullptr);
  EXPECT_NE(
      web_ui->GetController()->GetAs<ContextualTasksUIPostRearchitecture>(),
      nullptr);
}

}  // namespace contextual_tasks
