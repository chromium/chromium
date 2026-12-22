// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/read_anything/read_anything_controller.h"

#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/find_bar/find_bar.h"
#include "chrome/browser/ui/find_bar/find_bar_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_contents_wrapper.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_immersive_web_view.h"
#include "chrome/browser/ui/read_anything/read_anything_lifecycle_observer.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/read_anything/read_anything_service.h"
#include "chrome/browser/ui/read_anything/read_anything_service_factory.h"
#include "chrome/browser/ui/read_anything/read_anything_side_panel_web_view.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/find_result_waiter.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/blocked_content/popup_blocker_tab_helper.h"
#include "components/google/core/common/google_util.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/page_load_metrics/browser/page_load_metrics_test_waiter.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/pwn_open_url_helper.h"
#include "content/public/test/test_navigation_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/url_util.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/test/views_test_utils.h"

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#include "chrome/common/extensions/api/pdf_viewer_private.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/test_event_router_observer.h"
#endif  // BUILDFLAG(ENABLE_PDF)

using read_anything::mojom::ReadAnythingOpenTrigger;

class MockReadAnythingLifecycleObserver : public ReadAnythingLifecycleObserver {
 public:
  MOCK_METHOD(void,
              Activate,
              (bool active,
               ReadAnythingOpenTrigger,
               std::optional<base::TimeDelta>),
              (override));
  MOCK_METHOD(void, OnDestroyed, (), (override));
  MOCK_METHOD(void,
              OnPresentationTransitioned,
              (ReadAnythingOpenTrigger),
              (override));
  MOCK_METHOD(void, OnWillClose, (ReadAnythingCloseReason reason), (override));
};

class MockReadAnythingService : public ReadAnythingService {
 public:
  MockReadAnythingService() = default;
  ~MockReadAnythingService() override = default;

  MOCK_METHOD(void, OnReadAnythingShown, (), (override));
};

class ReadAnythingControllerBrowserTest : public InProcessBrowserTest {
 public:
  explicit ReadAnythingControllerBrowserTest(
      std::vector<base::test::FeatureRef> enabled_features = {},
      std::vector<base::test::FeatureRef> disabled_features = {}) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUp() override {
    ReadAnythingController::SetFreezeEmptyStateOnCreationForTesting(true);
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->ClearPref(
        prefs::kAccessibilityReadAnythingLastOpenedPresentationState);
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDown() override {
    ReadAnythingController::SetFreezeEmptyStateOnCreationForTesting(false);
    InProcessBrowserTest::TearDown();
  }

  content::WebContents* GetSidePanelWebContents() {
    auto* side_panel =
        BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
    auto* content_wrapper = side_panel->GetContentParentView();
    if (content_wrapper->children().empty()) {
      return nullptr;
    }
    auto* side_panel_view =
        static_cast<SidePanelWebUIView*>(content_wrapper->children()[0]);
    return side_panel_view->web_contents();
  }

  views::View* GetActiveImmersiveOverlay(
      BrowserWindowInterface* browser_ptr = nullptr) {
    if (!browser_ptr) {
      browser_ptr = browser();
    }

    int active_index = browser_ptr->GetTabStripModel()->active_index();
    return GetImmersiveOverlayForTab(active_index, browser_ptr);
  }

  views::View* GetImmersiveOverlayForTab(
      int tab_index,
      BrowserWindowInterface* browser_ptr = nullptr) {
    if (!browser_ptr) {
      browser_ptr = browser();
    }

    auto* contents =
        browser_ptr->GetTabStripModel()->GetWebContentsAt(tab_index);
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser_ptr);
    return browser_view->GetContentsContainerViewFor(contents)->GetViewByID(
        VIEW_ID_READ_ANYTHING_OVERLAY);
  }

  content::WebContents* GetImmersiveWebContents(
      BrowserWindowInterface* browser_ptr = nullptr) {
    views::View* overlay_view = GetActiveImmersiveOverlay(browser_ptr);
    if (!overlay_view || !overlay_view->GetVisible() ||
        overlay_view->children().empty()) {
      return nullptr;
    }
    views::WebView* web_view =
        static_cast<views::WebView*>(overlay_view->children()[0]);
    return web_view->GetWebContents();
  }

  void AwaitAndAssertOverlayVisibility(
      bool visible,
      BrowserWindowInterface* browser_ptr = nullptr) {
    if (!browser_ptr) {
      browser_ptr = browser();
    }
    views::View* overlay_view = GetActiveImmersiveOverlay(browser_ptr);
    ASSERT_TRUE(overlay_view);
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return visible == overlay_view->GetVisible(); }));
  }

  void AwaitAndAssertOverlayVisibilityForTab(int tab_index, bool visible) {
    EXPECT_TRUE(base::test::RunUntil([&]() {
      views::View* overlay_view = GetImmersiveOverlayForTab(tab_index);
      return overlay_view && visible == overlay_view->GetVisible();
    }));
  }

  void AssertOverlayVisibility(bool visible) {
    views::View* overlay_view = GetActiveImmersiveOverlay();
    ASSERT_TRUE(overlay_view);
    EXPECT_EQ(visible, overlay_view->GetVisible());
    if (visible) {
      ASSERT_FALSE(overlay_view->children().empty());
      views::WebView* web_view =
          static_cast<views::WebView*>(overlay_view->children()[0]);
      ASSERT_TRUE(web_view->GetWebContents());
    } else {
      if (!overlay_view->children().empty()) {
        views::WebView* web_view =
            static_cast<views::WebView*>(overlay_view->children()[0]);
        ASSERT_FALSE(web_view->GetWebContents());
      }
    }
  }

  void ShowUI(
      ReadAnythingController* controller,
      ReadAnythingOpenTrigger trigger = ReadAnythingOpenTrigger::kOmniboxChip) {
    controller->ShowInPreferredUI(trigger);
  }

  void ShowImmersiveUI(ReadAnythingController* controller,
                       ReadAnythingOpenTrigger trigger) {
    controller->ShowImmersiveUI(trigger);
  }

  void ShowSidePanelUI(ReadAnythingController* controller,
                       SidePanelOpenTrigger trigger) {
    controller->ShowSidePanelUI(trigger);
  }

  void CloseImmersiveUI(ReadAnythingController* controller,
                        ReadAnythingCloseReason reason) {
    controller->CloseImmersiveUI(reason);
  }

  void CloseSidePanelUI(ReadAnythingController* controller,
                        ReadAnythingCloseReason reason) {
    controller->CloseSidePanelUI(reason);
  }

  void ToggleUI(ReadAnythingController* controller,
                ReadAnythingOpenTrigger trigger) {
    controller->ToggleUI(trigger);
  }

  void TogglePresentation(ReadAnythingController* controller,
                          bool is_user_initiated) {
    controller->TogglePresentation(is_user_initiated);
  }

  void SetWebUiOwner(ReadAnythingController* controller,
                     ReadAnythingController::WebUiOwner new_owner) {
    controller->set_web_ui_owner(new_owner);
  }

  bool IsFocusOnMainPage() {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view->GetFocusManager()->GetFocusedView() ==
           browser_view->GetActiveContentsWebView();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

#if BUILDFLAG(ENABLE_PDF)
IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowSidePanelUI_PdfTranslation_DispatchesFitToWidth) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/pdf/test.pdf")));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));

  extensions::TestEventRouterObserver observer(
      extensions::EventRouter::Get(browser()->GetProfile()));

  auto* controller = ReadAnythingController::From(
      browser()->GetTabStripModel()->GetActiveTab());
  ASSERT_TRUE(controller);
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kPdfTranslation);

  observer.WaitForEventWithName(
      extensions::api::pdf_viewer_private::OnShouldUpdateViewport::kEventName);
}
#endif  // BUILDFLAG(ENABLE_PDF)

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_NotifiesObservers) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  MockReadAnythingLifecycleObserver observer;
  controller->AddObserver(&observer);

  base::RunLoop run_loop;
  EXPECT_CALL(observer, Activate(true, testing::_, testing::_))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  run_loop.Run();

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OnEntryShown_CalledWhenWebUIIsReused) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  MockReadAnythingLifecycleObserver observer;
  controller->AddObserver(&observer);

  // 1. Show Immersive UI (first time)
  base::RunLoop run_loop_1;
  EXPECT_CALL(observer, Activate(true, testing::_, testing::_))
      .WillOnce([&run_loop_1]() { run_loop_1.Quit(); });
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  run_loop_1.Run();

  // 2. Close Immersive UI
  base::RunLoop run_loop_2;
  EXPECT_CALL(observer, Activate(false, testing::_, testing::_))
      .WillOnce([&run_loop_2]() { run_loop_2.Quit(); });
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  run_loop_2.Run();

  // 3. Show Immersive UI (second time - reuse WebUI)
  base::RunLoop run_loop_3;
  EXPECT_CALL(observer, Activate(true, testing::_, testing::_))
      .WillOnce([&run_loop_3]() { run_loop_3.Quit(); });
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  run_loop_3.Run();

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_NotifiesObservers) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show it first
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  MockReadAnythingLifecycleObserver observer;
  controller->AddObserver(&observer);

  // Close it
  base::RunLoop run_loop;
  EXPECT_CALL(observer, Activate(false, testing::_, testing::_))
      .WillOnce([&run_loop, controller]() {
        EXPECT_EQ(controller->GetWebUiOwner(),
                  ReadAnythingController::WebUiOwner::kController);
        run_loop.Quit();
      });
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  run_loop.Run();

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_NotifiesObserversWithDuration) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  MockReadAnythingLifecycleObserver observer;
  controller->AddObserver(&observer);

  base::RunLoop show_loop;
  EXPECT_CALL(observer, Activate(true, testing::_, testing::_))
      .WillOnce([&show_loop]() { show_loop.Quit(); });

  // Show it first
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  show_loop.Run();

  // Close it
  base::RunLoop run_loop;
  EXPECT_CALL(observer, Activate(false, testing::_, testing::_))
      .WillOnce([&run_loop](
                    bool active, ReadAnythingOpenTrigger trigger,
                    std::optional<base::TimeDelta> completed_session_duration) {
        EXPECT_TRUE(completed_session_duration.has_value());
        run_loop.Quit();
      });
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  run_loop.Run();

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_NotifiesObserversOfCloseReason) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show it first
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);

  // Close it
  auto reason = ReadAnythingCloseReason::kClosedByUser;
  base::RunLoop run_loop;
  EXPECT_CALL(observer, OnWillClose(reason)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });
  CloseImmersiveUI(controller, reason);
  run_loop.Run();

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseSidePanelUI_NotifiesObserversOfCloseReason) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Show it first in side panel
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kReadAnythingContextMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);

  // Close it
  auto reason = ReadAnythingCloseReason::kClosedByUser;
  base::RunLoop run_loop;
  EXPECT_CALL(observer, OnWillClose(reason)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });
  CloseSidePanelUI(controller, reason);
  run_loop.Run();

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseSidePanelUI_RendererCrashed_NotifiesObservers) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  ShowSidePanelUI(controller, SidePanelOpenTrigger::kReadAnythingContextMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);

  auto reason = ReadAnythingCloseReason::kRendererCrashed;
  base::RunLoop run_loop;
  EXPECT_CALL(observer, OnWillClose(reason)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });
  CloseSidePanelUI(controller, reason);
  run_loop.Run();

  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       SidePanelBackgrounded_NotifiesObserversOfTabSwitched) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  ShowSidePanelUI(controller, SidePanelOpenTrigger::kReadAnythingContextMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);

  base::RunLoop run_loop;
  EXPECT_CALL(observer, OnWillClose(ReadAnythingCloseReason::kTabSwitched))
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  controller->OnSidePanelWillHide(SidePanelEntryHideReason::kBackgrounded);
  run_loop.Run();

  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseSidePanelUI_WhileLoading_DoesNotKeepCloseReason) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Ask to close the side panel before it finishes loading. It can't close
  // yet, so the close is dropped and the side panel opens anyway.
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  CloseSidePanelUI(controller, ReadAnythingCloseReason::kClosedByUser);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // The dropped close's reason isn't reported for the next close.
  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);
  EXPECT_CALL(observer, OnWillClose(ReadAnythingCloseReason::kTabSwitched));
  controller->OnSidePanelWillHide(SidePanelEntryHideReason::kBackgrounded);

  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TabDetached_NotifiesObservers) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  MockReadAnythingLifecycleObserver observer;
  controller->AddObserver(&observer);

  // Show IRM so that it is still showing when the tab is detached.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  EXPECT_CALL(observer, OnDestroyed()).Times(0);

  // Detach the tab and attach it to a new browser.
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(0);
  new_browser->GetTabStripModel()->AppendTab(std::move(detached_tab), true);

  testing::Mock::VerifyAndClearExpectations(&observer);

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OnDestroyed_NotifiesObservers) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  MockReadAnythingLifecycleObserver observer;
  controller->AddObserver(&observer);

  // Show IRM so that it is still showing when the tab is closed.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  EXPECT_CALL(observer, OnDestroyed()).WillOnce([&controller, &observer]() {
    // Cleanup
    controller->RemoveObserver(&observer);
  });

  tab->Close();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveFromAppMenu) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  AssertOverlayVisibility(/*visible=*/false);

  chrome::ExecuteCommandWithContext(
      browser(), IDC_SHOW_READING_MODE,
      actions::ActionInvocationContext::Builder()
          .SetProperty(
              kSidePanelOpenTriggerKey,
              static_cast<std::underlying_type_t<SidePanelOpenTrigger>>(
                  SidePanelOpenTrigger::kAppMenu))
          .Build());
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  AssertOverlayVisibility(/*visible=*/true);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ToggleImmersiveFromKeyboardShortcut) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  AssertOverlayVisibility(/*visible=*/false);

  chrome::ExecuteCommand(browser(), IDC_SHOW_READING_MODE_KEYBOARD);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  AssertOverlayVisibility(/*visible=*/true);

  chrome::ExecuteCommand(browser(), IDC_SHOW_READING_MODE_KEYBOARD);

  AssertOverlayVisibility(/*visible=*/false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveFromContextMenu) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);

  auto* controller = ReadAnythingController::From(tab);

  ASSERT_TRUE(controller);

  AssertOverlayVisibility(/*visible=*/false);

  content::WebContents* web_contents = tab->GetContents();
  TestRenderViewContextMenu menu(*web_contents->GetPrimaryMainFrame(),
                                 content::ContextMenuParams());
  menu.Init();
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE, 0);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  AssertOverlayVisibility(/*visible=*/true);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ContextMenuHidesReadingModeItemWhileOpenInSidePanel) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  content::WebContents* web_contents = tab->GetContents();
  // The context menu offers Reading Mode for selected text.
  auto has_reading_mode_item = [&]() {
    content::ContextMenuParams params;
    params.selection_text = u"selection text";
    params.page_url = web_contents->GetVisibleURL();
    TestRenderViewContextMenu menu(*web_contents->GetPrimaryMainFrame(),
                                   params);
    menu.Init();
    return menu.IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE);
  };

  EXPECT_TRUE(has_reading_mode_item());

  // Open Reading Mode in the side panel.
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_FALSE(has_reading_mode_item());

  // The item comes back as soon as the side panel starts closing, without
  // waiting for its closing animation.
  CloseSidePanelUI(controller, ReadAnythingCloseReason::kClosedByUser);
  EXPECT_TRUE(has_reading_mode_item());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_SetsWebUiOwner) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Check WebUI owner.
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OverlayExists_IsHidden) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* contents_container =
      browser_view->GetActiveContentsContainerView();
  ASSERT_NE(contents_container, nullptr);

  views::View* overlay_view = nullptr;
  int overlay_count = 0;

  for (views::View* child : contents_container->children()) {
    if (child->GetID() == VIEW_ID_READ_ANYTHING_OVERLAY) {
      overlay_view = child;
      overlay_count++;
    }
  }

  ASSERT_NE(overlay_view, nullptr) << "Overlay should exist by default.";
  EXPECT_EQ(1, overlay_count);
  EXPECT_FALSE(overlay_view->GetVisible()) << "Overlay should be hidden.";
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OverlayExistsOnSplitViews) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  std::vector<int> other_tab_indices = {1};
  split_tabs::SplitTabVisualData visual_data;
  split_tabs::SplitTabCreatedSource source =
      split_tabs::SplitTabCreatedSource::kToolbarButton;
  browser()->GetTabStripModel()->AddToNewSplit(other_tab_indices, visual_data,
                                               source);

  const auto ContainsReadAnythingOverlay = [](views::View* container) {
    if (!container) {
      return false;
    }

    for (views::View* child : container->children()) {
      if (child->GetID() == VIEW_ID_READ_ANYTHING_OVERLAY) {
        return true;
      }
    }

    return false;
  };

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* container_0 = browser_view->GetActiveContentsContainerView();
  ASSERT_NE(container_0, nullptr);
  ASSERT_TRUE(ContainsReadAnythingOverlay(container_0));

  browser()->GetTabStripModel()->ActivateTabAt(1);
  views::View* container_1 = browser_view->GetActiveContentsContainerView();
  ASSERT_NE(container_1, nullptr);
  ASSERT_NE(container_0, container_1);
  ASSERT_TRUE(ContainsReadAnythingOverlay(container_1));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_OverlayIsVisible) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Check overlay visibility and content.
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* overlay_view =
      browser_view->GetWidget()->GetContentsView()->GetViewByID(
          VIEW_ID_READ_ANYTHING_OVERLAY);
  ASSERT_TRUE(overlay_view);

  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_TRUE(overlay_view->GetVisible());
  EXPECT_FALSE(overlay_view->children().empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_CapturesMainPageWebContents) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  content::WebContents* main_contents = tab->GetContents();
  ASSERT_TRUE(main_contents);
  // Initial main-contents capture state is not being captured yet
  EXPECT_FALSE(main_contents->IsBeingVisiblyCaptured());

  // Show Immersive UI.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Wait for capture to start, because it requires Reading Mode to become
  // visible to trigger the capture.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return main_contents->IsBeingVisiblyCaptured(); }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_Idempotency) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show immersive mode
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* overlay_view =
      browser_view->GetWidget()->GetContentsView()->GetViewByID(
          VIEW_ID_READ_ANYTHING_OVERLAY);
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(overlay_view->GetVisible());
  ASSERT_EQ(1u, overlay_view->children().size());

  // Call ShowImmersiveUI again even though it's already showing
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);

  // Verify overlay is still visible and has only one child (and that there's no
  // crash)
  ASSERT_TRUE(overlay_view->GetVisible());
  ASSERT_EQ(1u, overlay_view->children().size());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_SetsWebUiOwner) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);

  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_HidesOverlay) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show immersive mode and confirm it's showing
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* overlay_view =
      browser_view->GetWidget()->GetContentsView()->GetViewByID(
          VIEW_ID_READ_ANYTHING_OVERLAY);
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(overlay_view->GetVisible());
  ASSERT_FALSE(overlay_view->children().empty());

  // Close immersive mode and confirm it's hidden
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  EXPECT_FALSE(overlay_view->GetVisible());
  EXPECT_TRUE(overlay_view->children().empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_ReleasesMainPageCapture) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  content::WebContents* main_contents = tab->GetContents();
  ASSERT_TRUE(main_contents);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return main_contents->IsBeingVisiblyCaptured(); }));

  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !main_contents->IsBeingVisiblyCaptured(); }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_PreservesWebUI) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show immersive mode
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Get the WebUI used in immersive mode
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* overlay_view =
      browser_view->GetWidget()->GetContentsView()->GetViewByID(
          VIEW_ID_READ_ANYTHING_OVERLAY);
  // The first child should be the web view. We cast to WebView to get the
  // WebContents.
  views::WebView* web_view =
      static_cast<views::WebView*>(overlay_view->children()[0]);
  content::WebContents* web_contents1 = web_view->GetWebContents();
  ASSERT_TRUE(web_contents1);

  // Simulate the UI being fully shown. If we don't do this, the controller
  // will think the UI failed to load and will recreate the wrapper upon
  // closing.
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Close immersive mode
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);

  // Get the WebUI wrapper again (now held by ReadAnythingController)
  ReadAnythingContentsWrapper wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kController);
  ASSERT_TRUE(wrapper->web_contents());

  // Verify it is the same WebContents
  EXPECT_EQ(web_contents1, wrapper->web_contents());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TabSwitch_ClosesImmersiveUI) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(tab_strip_model->GetWebContentsAt(0));
  ReadAnythingController* controller1 = ReadAnythingController::From(tab1);

  // Show immersive mode on first tab
  ShowImmersiveUI(controller1, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller1->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);

  // Add and switch to a second tab
  chrome::AddTabAt(browser(), GURL("about:blank"), /* index= */ 1,
                   /* foreground= */ true);

  // Verify controller1 is no longer in immersive mode
  EXPECT_EQ(controller1->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
  // Verify overlay is hidden
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* overlay_view =
      browser_view->GetWidget()->GetContentsView()->GetViewByID(
          VIEW_ID_READ_ANYTHING_OVERLAY);
  EXPECT_FALSE(overlay_view->GetVisible());
  EXPECT_TRUE(overlay_view->children().empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       FindBarTarget_UpdatesOnTabSwitch) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(tab_strip_model->GetWebContentsAt(0));
  ReadAnythingController* controller1 = ReadAnythingController::From(tab1);

  FindBarController* find_bar_controller = FindBarController::From(browser());
  ASSERT_TRUE(find_bar_controller);
  find_bar_controller->find_bar();

  // Show immersive mode on first tab
  ShowImmersiveUI(controller1, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  EXPECT_EQ(find_bar_controller->web_contents(), GetImmersiveWebContents());

  // Add and switch to a second tab
  chrome::AddTabAt(browser(), GURL("about:blank"), /* index= */ 1,
                   /* foreground= */ true);

  // Verify find bar controller targets the new tab.
  EXPECT_EQ(find_bar_controller->web_contents(),
            tab_strip_model->GetActiveTab()->GetContents());

  // Switch back to the first tab
  tab_strip_model->ActivateTabAt(0);

  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/0, /*visible=*/true);

  // Verify find bar controller targets the IRM WebContents again.
  EXPECT_EQ(find_bar_controller->web_contents(), GetImmersiveWebContents());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       FindBarTarget_SwapsToIRMAndBack) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  FindBarController* find_bar_controller = FindBarController::From(browser());
  ASSERT_TRUE(find_bar_controller);
  find_bar_controller->find_bar();

  // 1. Ensure the find bar controller is created and points to the tab.
  EXPECT_EQ(find_bar_controller->web_contents(), tab->GetContents());

  // 2. Open IRM.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(true);

  // 3. Verify find bar targets IRM.
  EXPECT_EQ(find_bar_controller->web_contents(), GetImmersiveWebContents());

  // 4. Close IRM.
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  AwaitAndAssertOverlayVisibility(false);

  // 5. Verify find bar targets the tab again.
  EXPECT_EQ(find_bar_controller->web_contents(), tab->GetContents());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       FindReply_ForwardsToFindTabHelper) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ReadAnythingController::From(tab);

  // 1. Open IRM.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(true);

  // 2. Get the IRM WebContents and inject test text.
  content::WebContents* irm_contents = GetImmersiveWebContents();
  ASSERT_TRUE(irm_contents);
  EXPECT_TRUE(content::WaitForLoadStop(irm_contents));
  EXPECT_TRUE(
      content::ExecJs(irm_contents,
                      "let p = document.createElement('p'); p.textContent = "
                      "'findme test findme'; document.body.appendChild(p);"));

  // 3. Get the FindTabHelper attached to the IRM WebContents.
  find_in_page::FindTabHelper* find_tab_helper =
      find_in_page::FindTabHelper::FromWebContents(irm_contents);
  ASSERT_TRUE(find_tab_helper);

  // 4. Initiate a find request and wait for the IPC reply.
  find_tab_helper->StartFinding(u"findme", /*forward_direction=*/true,
                                /*case_sensitive=*/false,
                                /*find_match=*/true, /*scroll_to_match=*/true,
                                /*run_synchronously_for_testing=*/true);
  ui_test_utils::FindResultWaiter observer(irm_contents);
  observer.Wait();

  // 5. Verify the FindTabHelper successfully received the forwarded reply.
  EXPECT_EQ(2, observer.number_of_matches());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       FindBarTarget_UpdatesOnSplitViewFocusChange) {
  // Setup split view
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  content::WaitForLoadStop(tab_strip_model->GetWebContentsAt(1));
  ASSERT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
      tab_strip_model->GetTabAtIndex(0), TabStripModel::CommandAddToSplit));
  tab_strip_model->ExecuteContextMenuCommand(tab_strip_model->GetTabAtIndex(0),
                                             TabStripModel::CommandAddToSplit);
  ASSERT_EQ(1, tab_strip_model->active_index());

  // Switch to Tab A and open IRM
  tab_strip_model->ActivateTabAt(0);
  tabs::TabInterface* tab_a = tab_strip_model->GetActiveTab();
  auto* controller_a = ReadAnythingController::From(tab_a);
  ShowImmersiveUI(controller_a, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Open FindBar explicitly
  FindBarController* find_bar_controller = FindBarController::From(browser());
  ASSERT_TRUE(find_bar_controller);
  find_bar_controller->Show();

  // Verify FindBar targets IRM on Tab A
  EXPECT_EQ(find_bar_controller->web_contents(), GetImmersiveWebContents());
  EXPECT_TRUE(find_bar_controller->find_bar()->IsFindBarVisible());

  // Activate Tab B
  tab_strip_model->ActivateTabAt(1);

  // Verify find bar controller targets the Tab B main webcontents.
  EXPECT_EQ(find_bar_controller->web_contents(),
            tab_strip_model->GetActiveTab()->GetContents());

  // Activate Tab A again
  tab_strip_model->ActivateTabAt(0);

  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/0, /*visible=*/true);

  // Verify find bar controller correctly targets the IRM WebContents again.
  EXPECT_EQ(find_bar_controller->web_contents(), GetImmersiveWebContents());

  // Verify that the FindBar remains visible.
  EXPECT_TRUE(find_bar_controller->find_bar()->IsFindBarVisible());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseImmersiveUI_Idempotency) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Ensure the WebUI hasn't been created yet
  EXPECT_FALSE(controller->GetWebUiOwner().has_value());

  // Calling CloseImmersiveUI shouldn't crash or change state
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  EXPECT_FALSE(controller->GetWebUiOwner().has_value());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ToggleImmersiveViaActionItem) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);

  auto* controller = ReadAnythingController::From(tab);

  ASSERT_TRUE(controller);

  auto& action_manager = actions::ActionManager::Get();
  auto* const read_anything_action = action_manager.FindAction(
      kActionSidePanelShowReadAnything,
      BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(read_anything_action);

  AssertOverlayVisibility(/*visible=*/false);

  // Create a context with a valid trigger for the action.
  actions::ActionInvocationContext context =
      actions::ActionInvocationContext::Builder()
          .SetProperty(kSidePanelOpenTriggerKey,
                       SidePanelOpenTrigger::kPinnedEntryToolbarButton)
          .Build();

  read_anything_action->InvokeAction(std::move(context));
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  AssertOverlayVisibility(/*visible=*/true);

  // Invoke the action again to close the immersive view.
  // Create a new context for the second invocation.
  actions::ActionInvocationContext context2 =
      actions::ActionInvocationContext::Builder()
          .SetProperty(kSidePanelOpenTriggerKey,
                       SidePanelOpenTrigger::kPinnedEntryToolbarButton)
          .Build();
  read_anything_action->InvokeAction(std::move(context2));

  AssertOverlayVisibility(/*visible=*/false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       GetWebUiOwner_InitialState) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       GetOrCreateWebUIWrapper_SetsState) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  EXPECT_FALSE(controller->GetWebUiOwner().has_value());

  // The wrapper is moved to the caller, so we must keep it alive.
  ReadAnythingContentsWrapper wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kSidePanel);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TransferWebUiOwnership_ResetsState) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  auto wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kSidePanel);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);

  // Fake that the UI was shown so that the wrapper isn't automatically
  // recreated (which is tested in
  // TransferWebUiOwnership_ForcesRecreationIfUiNotShown).
  controller->OnEntryShown(ReadAnythingOpenTrigger::kOmniboxChip);

  controller->TransferWebUiOwnership(
      std::move(wrapper), ReadAnythingController::WebUiOwner::kSidePanel);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TransferWebUiOwnership_ForcesRecreationIfUiNotShown) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // 1. Create the WebUI wrapper.
  // We do NOT show it, so `has_shown_ui_` remains false (default).
  ReadAnythingContentsWrapper wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kSidePanel);
  content::WebContents* original_contents = wrapper->web_contents();
  ASSERT_TRUE(original_contents);

  // 2. Transfer ownership back to the controller.
  // Because `has_shown_ui_` is false, this should trigger
  // `RecreateWebUIWrapper()`.
  controller->TransferWebUiOwnership(
      std::move(wrapper), ReadAnythingController::WebUiOwner::kSidePanel);

  // 3. Request the wrapper again.
  ReadAnythingContentsWrapper new_wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kSidePanel);

  // 4. Verify that we got a FRESH wrapper (different WebContents).
  EXPECT_NE(original_contents, new_wrapper->web_contents());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       GetWebUiOwner_SidePanelState) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->GetWebUiOwner() ==
           ReadAnythingController::WebUiOwner::kSidePanel;
  }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       GetOrCreateWebUIWrapper) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ReadAnythingContentsWrapper wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kController);
  EXPECT_TRUE(wrapper);
  EXPECT_TRUE(wrapper->web_contents());
  EXPECT_TRUE(wrapper->web_contents()->GetWebUI());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       WebUIContentsWrapperIsPassedToSidePanel) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Create the WebUI contents and get a pointer to it.
  ReadAnythingContentsWrapper wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kController);
  content::WebContents* controller_web_contents = wrapper->web_contents();
  ASSERT_TRUE(controller_web_contents);

  // Return the wrapper to the controller so it can be passed to the side panel.
  controller->SetWebUIWrapperForTest(std::move(wrapper));

  // Show Reading Mode.
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // Get the WebContents from the side panel and assert it's the same one.
  content::WebContents* side_panel_web_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_web_contents);

  EXPECT_EQ(controller_web_contents, side_panel_web_contents);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    OnTabStripModelChanged_ImmersiveShowsWhenTabBecomesActiveAgain) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(tab_strip_model->GetWebContentsAt(0));
  ReadAnythingController* controller1 = ReadAnythingController::From(tab1);
  ASSERT_TRUE(controller1);
  ShowImmersiveUI(controller1, ReadAnythingOpenTrigger::kOmniboxChip);

  views::View* overlay_view = GetImmersiveOverlayForTab(0);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Confirm that IRM is shown.
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(overlay_view->GetVisible());
  ASSERT_FALSE(overlay_view->children().empty());

  // Add a second tab.
  chrome::AddTabAt(browser(), GURL("about:blank"), /* index= */ 1,
                   /* foreground= */ true);

  // Confirm that IRM is hidden after tab switch.
  ASSERT_FALSE(overlay_view->GetVisible());
  ASSERT_TRUE(overlay_view->children().empty());

  // Switch back to the first tab.
  tab_strip_model->ActivateTabAt(0);

  // Confirm that IRM is shown again automatically.
  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/0, /*visible=*/true);
  ASSERT_FALSE(overlay_view->children().empty());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    OnTabStripModelChanged_NewBackgroundTabIsInactive_DoesNotCloseImmersive) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(tab_strip_model->GetWebContentsAt(0));
  ReadAnythingController* controller1 = ReadAnythingController::From(tab1);
  ShowImmersiveUI(controller1, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Add a new tab in the background (inactive).
  chrome::AddTabAt(browser(), GURL("about:blank"), /* index= */ 1,
                   /* foreground= */ false);

  // Confirm that IRM is still shown.
  views::View* overlay_view = GetActiveImmersiveOverlay();
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(overlay_view->GetVisible());
  ASSERT_FALSE(overlay_view->children().empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       WebContentsObserverPrimaryPageChangedCrossNavigation) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);

  // Navigate to a new page
  GURL url("about:blank");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Verify Immersive UI is closed
  AwaitAndAssertOverlayVisibility(/*visible=*/false);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);

  // Show Immersive UI again
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Navigate to another page
  GURL url2("https://www.example.com");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));

  // Verify Immersive UI is closed again
  AwaitAndAssertOverlayVisibility(/*visible=*/false);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    WebContentsObserverPrimaryPageChangedFragmentNavigation) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Navigate to initial page
  GURL url("about:blank");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Show Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);

  // Perform fragment navigation
  GURL same_doc_url("about:blank#same");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), same_doc_url));

  // Verify Immersive UI is still open (PrimaryPageChanged is not called)
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    ShowImmersiveUIImmediatelyFollowedByShowSidePanelUI_DoesNotCrash) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Open Side Panel immediately followed by opening Immersive UI (before the
  // WebUI has a chance to load)
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify Immersive UI is open (and did not crash)
  views::View* overlay_view = GetActiveImmersiveOverlay();
  ASSERT_TRUE(overlay_view);
  EXPECT_TRUE(overlay_view->GetVisible());
  EXPECT_FALSE(overlay_view->children().empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       UnresponsiveRenderer_ClosesImmersive) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  content::SimulateUnresponsiveRenderer(
      GetImmersiveWebContents(),
      GetImmersiveWebContents()->GetPrimaryMainFrame()->GetRenderWidgetHost());

  AwaitAndAssertOverlayVisibility(/*visible=*/false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersive_AfterUnresponsiveRenderer_DoesNotCrash) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  content::WebContents* starting_contents = GetImmersiveWebContents();
  content::WaitForLoadStop(starting_contents);

  content::SimulateUnresponsiveRenderer(
      starting_contents,
      starting_contents->GetPrimaryMainFrame()->GetRenderWidgetHost());
  AwaitAndAssertOverlayVisibility(/*visible=*/false);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  // The web contents would be the same if it was not recreated.
  EXPECT_NE(GetImmersiveWebContents(), starting_contents);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       UnresponsiveRenderer_ClosesSidePanel) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kReadAnythingOmniboxChip);
  // Wait until the side panel is showing.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  content::SimulateUnresponsiveRenderer(
      GetSidePanelWebContents(),
      GetSidePanelWebContents()->GetPrimaryMainFrame()->GetRenderWidgetHost());

  // Verify Side Panel is closed
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowSidePanelUI_AfterUnresponsiveRenderer_DoesNotCrash) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kReadAnythingOmniboxChip);
  // Wait until the side panel is showing.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  content::WebContents* starting_contents = GetSidePanelWebContents();

  content::SimulateUnresponsiveRenderer(
      starting_contents,
      starting_contents->GetPrimaryMainFrame()->GetRenderWidgetHost());
  // Wait until Side Panel is closed.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kReadAnythingOmniboxChip);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  // The web contents would be the same if it was not recreated.
  EXPECT_NE(GetSidePanelWebContents(), starting_contents);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       RecreateWebUIWrapper_RecreatesWebUIWrapperOnNextShow) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  content::WebContents* starting_contents = GetImmersiveWebContents();

  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  controller->RecreateWebUIWrapper();
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // The web contents would be the same if it was not recreated.
  EXPECT_NE(GetImmersiveWebContents(), starting_contents);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_ClosesSidePanel) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Open Side Panel
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // Get the WebUI from the side panel
  content::WebContents* side_panel_web_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_web_contents);

  // Open Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Verify Side Panel is closed
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // Verify Immersive UI is open
  views::View* overlay_view = GetActiveImmersiveOverlay();
  ASSERT_TRUE(overlay_view);
  EXPECT_TRUE(overlay_view->GetVisible());
  EXPECT_FALSE(overlay_view->children().empty());

  // Verify the same WebUI is used in the immersive overlay
  EXPECT_EQ(side_panel_web_contents, GetImmersiveWebContents());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowSidePanelUI_ClosesImmersiveUI) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Open Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);

  // Get the WebUI from the immersive overlay
  content::WebContents* immersive_ui_web_contents = GetImmersiveWebContents();
  ASSERT_TRUE(immersive_ui_web_contents);

  // Open Side Panel
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);

  // Verify Immersive UI is closed
  views::View* overlay_view = GetActiveImmersiveOverlay();
  ASSERT_TRUE(overlay_view);
  EXPECT_FALSE(overlay_view->GetVisible());
  EXPECT_TRUE(overlay_view->children().empty());

  // Verify Side Panel is showing
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // Verify the same WebUI is used in the side panel
  EXPECT_EQ(immersive_ui_web_contents, GetSidePanelWebContents());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    DetachAndAttachToNewWindow_PreservesWebUI_AndTabSwitchObserver) {
  // 1. Open IRM in initial window
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  content::WebContents* initial_web_contents = GetImmersiveWebContents();
  ASSERT_TRUE(initial_web_contents);

  // 2. Create new window
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());

  // 3. Detach tab and attach to new window
  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(0);
  new_browser->GetTabStripModel()->AppendTab(std::move(detached_tab), true);

  // 4. Open IRM in new window
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true, new_browser);

  // 5. Verify same WebContents
  content::WebContents* new_web_contents = GetImmersiveWebContents(new_browser);
  EXPECT_EQ(initial_web_contents, new_web_contents);

  // 6. Open new tab in new window and verify IRM closes, confirming that we're
  // still tracking tab switches in the new window.
  chrome::AddTabAt(new_browser, GURL("about:blank"), -1, true);
  AwaitAndAssertOverlayVisibility(/*visible=*/false, new_browser);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
  EXPECT_FALSE(GetImmersiveWebContents(new_browser));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ToggleUI_OpensImmersive) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Toggle UI (open)
  ToggleUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify Immersive UI is open
  AssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ToggleUI_ClosesImmersive) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Toggle UI (close)
  ToggleUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Verify Immersive UI is closed
  AssertOverlayVisibility(/*visible=*/false);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ToggleUI_ClosesSidePanel) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Open Side Panel
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // Toggle UI (with side panel open)
  ToggleUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Verify Side Panel is closed
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TogglePresentation_FromImmersive_OpensSidePanel) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Open Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);

  // Toggle Presentation
  TogglePresentation(controller, /*is_user_initiated=*/true);

  // Verify Immersive UI is closed and Side Panel is open
  AssertOverlayVisibility(/*visible=*/false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TogglePresentation_FromSidePanel_OpensImmersive) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Open Side Panel
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);

  // Toggle Presentation
  TogglePresentation(controller, /*is_user_initiated=*/true);

  // Verify Side Panel is closed and Immersive UI is open
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  AssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TogglePresentation_WhenClosed_DoesNothing) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Ensure initially closed
  AssertOverlayVisibility(/*visible=*/false);
  ASSERT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadAnything)));
  EXPECT_NE(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
  EXPECT_NE(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);

  // Toggle Presentation
  TogglePresentation(controller, /*is_user_initiated=*/true);

  // Verify still closed
  AssertOverlayVisibility(/*visible=*/false);
  ASSERT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadAnything)));
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    TogglePresentation_NotifiesPresentationTransitionedNotActivate) {
  auto* service = static_cast<MockReadAnythingService*>(
      ReadAnythingServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          browser()->GetProfile(),
          base::BindRepeating([](content::BrowserContext* /*context*/)
                                  -> std::unique_ptr<KeyedService> {
            return std::make_unique<MockReadAnythingService>();
          })));
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);

  // Open Immersive UI
  base::RunLoop show_loop;
  EXPECT_CALL(observer, Activate(true, testing::_, testing::_))
      .WillOnce([&show_loop]() { show_loop.Quit(); });
  EXPECT_CALL(*service, OnReadAnythingShown()).Times(1);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  show_loop.Run();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return controller->has_shown_ui(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(service);

  // Switching presentations completes within TogglePresentation(), and moves
  // the session instead of closing and reopening Reading Mode.
  EXPECT_CALL(observer, Activate).Times(0);
  EXPECT_CALL(
      observer,
      OnPresentationTransitioned(
          ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton))
      .Times(1);
  EXPECT_CALL(*service, OnReadAnythingShown()).Times(0);
  TogglePresentation(controller, /*is_user_initiated=*/true);
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(service);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);

  // So does switching back to the immersive overlay.
  EXPECT_CALL(observer, Activate).Times(0);
  EXPECT_CALL(
      observer,
      OnPresentationTransitioned(
          ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton))
      .Times(1);
  EXPECT_CALL(*service, OnReadAnythingShown()).Times(0);
  TogglePresentation(controller, /*is_user_initiated=*/true);
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(service);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       TogglePresentation_BeforeWebUIVisible_StartsNewSession) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);

  // Hide the browser widget so the hosted WebContents stays non-visible even
  // after WebUI JS signals it is ready to show.
  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->Hide();

  base::RunLoop show_loop;
  EXPECT_CALL(observer,
              Activate(true, ReadAnythingOpenTrigger::kOmniboxChip, testing::_))
      .WillOnce([&show_loop]() { show_loop.Quit(); });
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  show_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&observer);

  ASSERT_FALSE(controller->has_shown_ui());
  content::WebContents* original_contents = GetImmersiveWebContents();
  ASSERT_TRUE(original_contents);

  // Because the WebUI never became visible, TransferWebUiOwnership() marks it
  // for recreation on close, so switching presentations ends the old session
  // and starts a new one in the side panel.
  EXPECT_CALL(observer, OnPresentationTransitioned).Times(0);
  base::RunLoop recreate_loop;
  {
    testing::InSequence sequence;
    EXPECT_CALL(observer,
                Activate(false, testing::_, testing::Optional(testing::_)));
    EXPECT_CALL(
        observer,
        Activate(true,
                 ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton,
                 std::optional<base::TimeDelta>()))
        .WillOnce([&recreate_loop]() { recreate_loop.Quit(); });
  }
  TogglePresentation(controller, /*is_user_initiated=*/true);
  recreate_loop.Run();

  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
  EXPECT_NE(GetSidePanelWebContents(), original_contents);

  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    ShowSidePanelUI_WhileImmersiveShown_TransitionsWithTrigger) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  testing::NiceMock<MockReadAnythingLifecycleObserver> observer;
  controller->AddObserver(&observer);

  // Open Immersive UI
  base::RunLoop show_loop;
  EXPECT_CALL(observer, Activate(true, testing::_, testing::_))
      .WillOnce([&show_loop]() { show_loop.Quit(); });
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  show_loop.Run();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return controller->has_shown_ui(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // An entry point that opens the side panel moves the session there, and
  // observers get its open trigger.
  EXPECT_CALL(observer, Activate).Times(0);
  base::RunLoop side_panel_loop;
  EXPECT_CALL(observer,
              OnPresentationTransitioned(ReadAnythingOpenTrigger::kAppMenu))
      .WillOnce([&side_panel_loop]() { side_panel_loop.Quit(); });
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  side_panel_loop.Run();
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Cleanup
  controller->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_SetsMainPageAccessibility) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* contents_view =
      browser_view->GetContentsContainerViewFor(tab->GetContents())
          ->GetViewByID(VIEW_ID_TAB_CONTAINER);
  ASSERT_TRUE(contents_view);

  // 1) Before IRM is open, main webpage is accessible to accessibility
  // technology and keyboard focus.
  ASSERT_FALSE(contents_view->GetViewAccessibility().GetIsIgnored());

  // WebView's virtual IsLeaf() combines explicit leafiness (is_leaf_) with
  // structural leafiness (e.g. having a ChildTreeID makes it a leaf in the
  // Views tree). To check the explicitly set leafiness, we must call
  // ViewAccessibility::IsLeaf() directly.
  ASSERT_FALSE(
      contents_view->GetViewAccessibility().ViewAccessibility::IsLeaf());

  ASSERT_TRUE(contents_view->GetViewAccessibility().IsAccessibilityFocusable());
  EXPECT_TRUE(contents_view->IsFocusable());

  // Wait for the child tree ID to be set asynchronously
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return contents_view->GetViewAccessibility().GetChildTreeID() !=
           ui::AXTreeIDUnknown();
  }));
  ui::AXTreeID main_tree_id =
      contents_view->GetViewAccessibility().GetChildTreeID();
  ASSERT_EQ(main_tree_id,
            tab->GetContents()->GetPrimaryMainFrame()->GetAXTreeID());

  // 2) Show Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);

  // Main webpage is NOT accessible to accessibility technology or keyboard
  // focus while IRM is open.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return contents_view->GetViewAccessibility().GetIsIgnored(); }));
  ASSERT_TRUE(
      contents_view->GetViewAccessibility().ViewAccessibility::IsLeaf());
  ASSERT_FALSE(
      contents_view->GetViewAccessibility().IsAccessibilityFocusable());
  ASSERT_FALSE(contents_view->IsFocusable());
  ASSERT_EQ(contents_view->GetViewAccessibility().GetChildTreeID(),
            ui::AXTreeIDUnknown());

  // 3) Close Immersive UI
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  AssertOverlayVisibility(/*visible=*/false);

  // Main webpage is accessible again
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !contents_view->GetViewAccessibility().GetIsIgnored(); }));
  ASSERT_FALSE(
      contents_view->GetViewAccessibility().ViewAccessibility::IsLeaf());
  ASSERT_TRUE(contents_view->GetViewAccessibility().IsAccessibilityFocusable());
  ASSERT_TRUE(contents_view->IsFocusable());

  // The ChildTreeID should be restored to the main frame's accessibility tree.
  ASSERT_EQ(contents_view->GetViewAccessibility().GetChildTreeID(),
            main_tree_id);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OnEntryShownAndHidden_NotifiesService) {
  base::HistogramTester histogram_tester;
  auto* service = static_cast<MockReadAnythingService*>(
      ReadAnythingServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          browser()->GetProfile(),
          base::BindRepeating([](content::BrowserContext* /*context*/)
                                  -> std::unique_ptr<KeyedService> {
            return std::make_unique<MockReadAnythingService>();
          })));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Expect service to be notified of show.
  EXPECT_CALL(*service, OnReadAnythingShown()).Times(1);
  controller->OnEntryShown(ReadAnythingOpenTrigger::kOmniboxChip);
  testing::Mock::VerifyAndClearExpectations(service);

  controller->OnEntryHidden();
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.HiddenBeforeShown", false, 1);
  testing::Mock::VerifyAndClearExpectations(service);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OnEntryShown_RecordsSelectionMetric) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ReadAnythingController::From(tab);

  // Initial open without selection and verify proper logging.
  controller->OnEntryShown(ReadAnythingOpenTrigger::kOmniboxChip);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.MainPanelSelectionOnOpen", false, 1);
  controller->OnEntryHidden();

  // Select text.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("data:text/html,Hello world")));
  content::WebContents* web_contents = tab->GetContents();
  content::WaitForLoadStop(web_contents);
  web_contents->Focus();
  web_contents->SelectAll();

  // Wait for the selection update to reach the browser process.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::RenderWidgetHostView* view =
        web_contents->GetRenderWidgetHostView();
    return view && !view->GetSelectedText().empty();
  }));

  // Open again with selection and verify proper logging.
  controller->OnEntryShown(ReadAnythingOpenTrigger::kOmniboxChip);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.MainPanelSelectionOnOpen", true, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.MainPanelSelectionOnOpen", 2);

  // Toggle view (transition).
  ShowSidePanelUI(controller,
                  SidePanelOpenTrigger::kReadAnythingTogglePresentationButton);
  // Total count should still be 2.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.MainPanelSelectionOnOpen", 2);

  // Tab switch.
  controller->OnEntryHidden();  // Away from tab
  controller->OnEntryShown(ReadAnythingOpenTrigger::kTabSwitch);  // Back to tab
  // Total count should still be 2.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.MainPanelSelectionOnOpen", 2);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    SwitchBetweenImmersiveAndSidePanel_DoesNotRecordHistogram) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return controller->has_shown_ui(); }));

  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);

  // Verify Side Panel is open and Immersive UI is closed.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  AssertOverlayVisibility(/*visible=*/false);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.HiddenBeforeShown", 0);

  side_panel_ui->Close();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.HiddenBeforeShown", false, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OnEntryHidden_HiddenBeforeShownRecordsHistogram) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  controller->OnEntryHidden();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.HiddenBeforeShown", true, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    SwitchBetweenSidePanelAndImmersive_DoesNotRecordHistogram) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  ShowSidePanelUI(controller, SidePanelOpenTrigger::kReadAnythingOmniboxChip);

  // Verify Side Panel is open and Immersive UI is closed.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return controller->has_shown_ui(); }));
  AssertOverlayVisibility(/*visible=*/false);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kAppMenu);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify Side Panel is closed and Immersive UI is open.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  AssertOverlayVisibility(/*visible=*/true);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 0);

  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  AssertOverlayVisibility(/*visible=*/false);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ShownDurationMax1Day", 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveUI_OverlayIsVisibleAfterWebUIShown) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);

  // Check overlay visibility and content.
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* overlay_view =
      browser_view->GetWidget()->GetContentsView()->GetViewByID(
          VIEW_ID_READ_ANYTHING_OVERLAY);
  ASSERT_TRUE(overlay_view);
  EXPECT_FALSE(overlay_view->GetVisible());
  EXPECT_FALSE(overlay_view->children().empty());

  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  ASSERT_TRUE(overlay_view->GetVisible());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OpenURLFromTab_InImmersiveMode_OpensNewTab) {
  // Navigate to a page to have content to select.
  GURL url(embedded_test_server()->GetURL("/simple.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Get controller.
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show immersive reading mode.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Get the immersive web contents.
  content::WebContents* immersive_web_contents = GetImmersiveWebContents();
  ASSERT_TRUE(immersive_web_contents);

  // Wait for the web contents to be ready.
  EXPECT_TRUE(content::WaitForLoadStop(immersive_web_contents));

  // Simulate selecting text.
  ASSERT_TRUE(content::ExecJs(immersive_web_contents,
                              "const p = document.createElement('p');"
                              "p.textContent = 'test';"
                              "document.body.appendChild(p);"
                              "const range = document.createRange();"
                              "range.selectNodeContents(p);"
                              "const selection = window.getSelection();"
                              "selection.removeAllRanges();"
                              "selection.addRange(range);"));

  // Simulate "Search Google for" action.
  content::ContextMenuParams params;
  params.page_url = GURL("http://example.com");
  params.selection_text = u"test";

  TestRenderViewContextMenu menu(*immersive_web_contents->GetPrimaryMainFrame(),
                                 params);
  menu.Init();

  // Add a waiter for the new tab.
  ui_test_utils::TabAddedWaiter tab_waiter(browser());
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_SEARCHWEBFOR, 0);
  tab_waiter.Wait();

  // Verify the new tab was opened with the correct search args.
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  content::WebContents* new_tab =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  const TemplateURL* default_provider =
      template_url_service->GetDefaultSearchProvider();
  ASSERT_TRUE(default_provider);
  TemplateURLRef::SearchTermsArgs search_args(u"test");
  GURL expected_url(default_provider->url_ref().ReplaceSearchTerms(
      search_args, template_url_service->search_terms_data()));
  if (google_util::IsGoogleSearchUrl(expected_url)) {
    expected_url = net::AppendOrReplaceQueryParameter(expected_url, "source",
                                                      "chrome.ctxt");
  }

  EXPECT_EQ(expected_url, new_tab->GetURL());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OpenURLFromTab_BlocksProhibitedSchemes) {
  // 1. Check Immersive mode.
  GURL url(embedded_test_server()->GetURL("/simple.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  content::WebContents* immersive_contents = GetImmersiveWebContents();
  ASSERT_TRUE(immersive_contents);
  content::WebContentsDelegate* immersive_delegate =
      immersive_contents->GetDelegate();
  ASSERT_TRUE(immersive_delegate);

  int initial_tab_count = browser()->GetTabStripModel()->count();

  content::OpenURLParams chrome_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("chrome://settings/"),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(nullptr, immersive_delegate->OpenURLFromTab(
                         immersive_contents, chrome_params, base::DoNothing()));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());

  content::OpenURLParams file_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("file:///etc/passwd"),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(nullptr, immersive_delegate->OpenURLFromTab(
                         immersive_contents, file_params, base::DoNothing()));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());

  content::OpenURLParams js_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("javascript:alert(1)"),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(nullptr, immersive_delegate->OpenURLFromTab(
                         immersive_contents, js_params, base::DoNothing()));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());

  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  AssertOverlayVisibility(/*visible=*/false);

  // 2. Check Side Panel mode.
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_contents);
  content::WebContentsDelegate* side_panel_delegate =
      side_panel_contents->GetDelegate();
  ASSERT_TRUE(side_panel_delegate);

  EXPECT_EQ(nullptr,
            side_panel_delegate->OpenURLFromTab(
                side_panel_contents, chrome_params, base::DoNothing()));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());

  EXPECT_EQ(nullptr, side_panel_delegate->OpenURLFromTab(
                         side_panel_contents, file_params, base::DoNothing()));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());

  EXPECT_EQ(nullptr, side_panel_delegate->OpenURLFromTab(
                         side_panel_contents, js_params, base::DoNothing()));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OpenURLFromTab_OnlyAllowsWebSchemes) {
  // Links rendered in Reading Mode come from distilled web content, so only
  // http and https targets are expected to reach the main browser.
  GURL url(embedded_test_server()->GetURL("/simple.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // 1. Check Immersive mode.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  content::WebContents* immersive_contents = GetImmersiveWebContents();
  ASSERT_TRUE(immersive_contents);
  content::WebContentsDelegate* immersive_delegate =
      immersive_contents->GetDelegate();
  ASSERT_TRUE(immersive_delegate);

  int initial_tab_count = browser()->GetTabStripModel()->count();
  auto* popup_blocker = blocked_content::PopupBlockerTabHelper::FromWebContents(
      tab->GetContents());
  ASSERT_TRUE(popup_blocker);

  const GURL non_web_urls[] = {
      GURL("data:text/html,<p>hi</p>"),
      GURL("filesystem:http://example.com/temporary/a"),
      GURL("blob:null/abc"),
      GURL("about:blank"),
      GURL("devtools://devtools/bundled/inspector.html"),
      GURL("chrome-extension://abc/popup.html"),
  };
  for (const GURL& target : non_web_urls) {
    content::OpenURLParams params =
        content::OpenURLParams::CreateBrowserInitiated(
            target, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            ui::PAGE_TRANSITION_LINK);
    EXPECT_EQ(nullptr, immersive_delegate->OpenURLFromTab(
                           immersive_contents, params, base::DoNothing()))
        << target;
    EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count())
        << target;
  }
  // The requests are dropped by the host before reaching the main browser, so
  // the popup blocker on the underlying tab never sees them.
  EXPECT_EQ(0u, popup_blocker->GetBlockedPopupsCount());

  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  AssertOverlayVisibility(/*visible=*/false);

  // 2. Check Side Panel mode.
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_contents);
  content::WebContentsDelegate* side_panel_delegate =
      side_panel_contents->GetDelegate();
  ASSERT_TRUE(side_panel_delegate);

  for (const GURL& target : non_web_urls) {
    content::OpenURLParams params =
        content::OpenURLParams::CreateBrowserInitiated(
            target, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            ui::PAGE_TRANSITION_LINK);
    EXPECT_EQ(nullptr, side_panel_delegate->OpenURLFromTab(
                           side_panel_contents, params, base::DoNothing()))
        << target;
    EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count())
        << target;
  }
  EXPECT_EQ(0u, popup_blocker->GetBlockedPopupsCount());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    HandleKeyboardEvent_WhenFullscreenInImmersiveMode_EscapeClosesFullscreen) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  views::View* overlay_view = GetActiveImmersiveOverlay();
  AssertOverlayVisibility(/*visible=*/true);

  // Get the ReadAnythingImmersiveWebView
  ASSERT_FALSE(overlay_view->children().empty());
  ReadAnythingImmersiveWebView* web_view =
      static_cast<ReadAnythingImmersiveWebView*>(overlay_view->children()[0]);

  // Put the browser in fullscreen mode
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());

  // Create an event that holds down the escape button
  input::NativeWebKeyboardEvent escape_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
  escape_event.windows_key_code = ui::VKEY_ESCAPE;
  web_view->HandleKeyboardEvent(web_view->GetWebContents(), escape_event);

  // Wait for the "press and hold" timer (1.5s) to trigger the exit.
  // We use a FullscreenWaiter to wait for the state change.
  ui_test_utils::FullscreenWaiter waiter(browser(),
                                         {.browser_fullscreen = false});
  waiter.Wait();

  // Verify the browser has exited fullscreen.
  ASSERT_FALSE(browser()->GetWindow()->IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    HandleKeyboardEvent_WhenFullscreenInSidePanelMode_EscapeClosesFullscreen) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  auto* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
  auto* content_wrapper = side_panel->GetContentParentView();
  ASSERT_FALSE(content_wrapper->children().empty());
  auto* sp_view = static_cast<ReadAnythingSidePanelWebView*>(
      content_wrapper->children()[0]);
  ASSERT_TRUE(sp_view);

  // Put the browser in fullscreen mode
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());

  // Create an event that holds down the escape button
  input::NativeWebKeyboardEvent escape_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
  escape_event.windows_key_code = ui::VKEY_ESCAPE;
  sp_view->HandleKeyboardEvent(sp_view->GetWebContents(), escape_event);

  // Wait for the "press and hold" timer (1.5s) to trigger the exit.
  ui_test_utils::FullscreenWaiter waiter(browser(),
                                         {.browser_fullscreen = false});
  waiter.Wait();

  // Verify the browser has exited fullscreen.
  ASSERT_FALSE(browser()->GetWindow()->IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       AddTabToSplitView_IrmStaysOnSourceTab) {
  // Setup tabs A and B
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());
  tabs::TabInterface* tab_a = tab_strip_model->GetActiveTab();
  ASSERT_TRUE(tab_a);
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  // Tab B is active (newly added tab)
  ASSERT_EQ(2, tab_strip_model->count());
  ASSERT_EQ(1, tab_strip_model->active_index());
  content::WaitForLoadStop(tab_strip_model->GetWebContentsAt(1));
  tabs::TabInterface* tab_b = tab_strip_model->GetActiveTab();
  ReadAnythingController* ra_controller_tab_b =
      ReadAnythingController::From(tab_b);
  ASSERT_TRUE(ra_controller_tab_b);

  // Open IRM on Tab B.
  ShowImmersiveUI(ra_controller_tab_b, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify IRM is shown on Tab B.
  AssertOverlayVisibility(/*visible=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ra_controller_tab_b->has_shown_ui(); }));

  // Add Tab A to split view with current window (Tab B).
  ASSERT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
      tab_strip_model->GetTabAtIndex(0), TabStripModel::CommandAddToSplit));
  tab_strip_model->ExecuteContextMenuCommand(tab_strip_model->GetTabAtIndex(0),
                                             TabStripModel::CommandAddToSplit);

  // Verify IRM is still shown on Tab B.
  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/1, /*visible=*/true);

  // Verify IRM is not shown on Tab A.
  ASSERT_FALSE(GetImmersiveOverlayForTab(0)->GetVisible());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       AddTabsToSplitView_IrmStaysOnBothTabs) {
  // Setup tab A and get the RAController
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());
  tabs::TabInterface* tab_a = tab_strip_model->GetActiveTab();
  ReadAnythingController* ra_controller_tab_a =
      ReadAnythingController::From(tab_a);
  ASSERT_TRUE(ra_controller_tab_a);
  ASSERT_EQ(1, tab_strip_model->count());
  ASSERT_EQ(0, tab_strip_model->active_index());

  // Open IRM on Tab A.
  ShowImmersiveUI(ra_controller_tab_a, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  // Verify IRM is shown.
  AssertOverlayVisibility(/*visible=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ra_controller_tab_a->has_shown_ui(); }));

  // Setup tab B and get the RAController
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  // Tab B is active
  ASSERT_EQ(2, tab_strip_model->count());
  ASSERT_EQ(1, tab_strip_model->active_index());
  content::WaitForLoadStop(tab_strip_model->GetWebContentsAt(1));

  // Confirm overlay is closed due to tab switch.
  AssertOverlayVisibility(/*visible=*/false);
  tabs::TabInterface* tab_b = tab_strip_model->GetActiveTab();
  ReadAnythingController* ra_controller_tab_b =
      ReadAnythingController::From(tab_b);
  ASSERT_TRUE(ra_controller_tab_b);

  // Open IRM on Tab B.
  ShowImmersiveUI(ra_controller_tab_b, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify IRM is shown.
  AssertOverlayVisibility(/*visible=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ra_controller_tab_b->has_shown_ui(); }));

  // Add Tab A (index 0) to split view with current window (Tab B).
  // This simulates right-clicking Tab A and selecting "Add to split view".
  ASSERT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
      tab_strip_model->GetTabAtIndex(0), TabStripModel::CommandAddToSplit));
  tab_strip_model->ExecuteContextMenuCommand(tab_strip_model->GetTabAtIndex(0),
                                             TabStripModel::CommandAddToSplit);
  // Verify split creation
  std::optional<split_tabs::SplitTabId> split_id =
      tab_strip_model->GetSplitForTab(1);
  ASSERT_TRUE(split_id.has_value());
  EXPECT_EQ(split_id, tab_strip_model->GetSplitForTab(0));

  // Verify IRM is visible on both tabs
  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/0, /*visible=*/true);

  views::View* overlay_view0 = GetImmersiveOverlayForTab(0);
  ASSERT_TRUE(overlay_view0);

  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/1, /*visible=*/true);
  views::View* overlay_view1 = GetImmersiveOverlayForTab(1);
  ASSERT_TRUE(overlay_view1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OpenIrmInSplitView_ShowsOnActiveSide) {
  // Setup split view
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  content::WaitForLoadStop(tab_strip_model->GetWebContentsAt(1));
  ASSERT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
      tab_strip_model->GetTabAtIndex(0), TabStripModel::CommandAddToSplit));
  tab_strip_model->ExecuteContextMenuCommand(tab_strip_model->GetTabAtIndex(0),
                                             TabStripModel::CommandAddToSplit);
  ASSERT_EQ(1, tab_strip_model->active_index());

  // Open IRM on active tab (Tab B)
  tabs::TabInterface* tab_b = tab_strip_model->GetActiveTab();
  auto* controller_b = ReadAnythingController::From(tab_b);
  ShowImmersiveUI(controller_b, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify IRM on Tab B
  views::View* overlay_view1 = GetImmersiveOverlayForTab(1);
  ASSERT_TRUE(overlay_view1);
  ASSERT_TRUE(overlay_view1->GetVisible());

  // Verify no IRM on Tab A
  views::View* overlay_view0 = GetImmersiveOverlayForTab(0);
  ASSERT_TRUE(overlay_view0);
  ASSERT_FALSE(overlay_view0->GetVisible());

  // Activate Tab A
  tab_strip_model->ActivateTabAt(0);

  // Open IRM on active tab (Tab A)
  tabs::TabInterface* tab_a = tab_strip_model->GetActiveTab();
  auto* controller_a = ReadAnythingController::From(tab_a);
  ShowImmersiveUI(controller_a, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify IRM on Tab A
  overlay_view0 = GetImmersiveOverlayForTab(0);
  ASSERT_TRUE(overlay_view0);
  ASSERT_TRUE(overlay_view0->GetVisible());

  // Verify IRM still on Tab B (it shouldn't close just because we activated
  // another tab in the split group, unlike normal tab switching)
  overlay_view1 = GetImmersiveOverlayForTab(1);
  ASSERT_TRUE(overlay_view1);
  ASSERT_TRUE(overlay_view1->GetVisible());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseIrmInSplitView_ClosesOnActiveSide) {
  // Setup split view with IRM open on both sides
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab_a = tab_strip_model->GetActiveTab();
  auto* controller_a = ReadAnythingController::From(tab_a);
  ShowImmersiveUI(controller_a, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  content::WaitForLoadStop(tab_strip_model->GetWebContentsAt(1));
  tabs::TabInterface* tab_b = tab_strip_model->GetActiveTab();
  auto* controller_b = ReadAnythingController::From(tab_b);
  ShowImmersiveUI(controller_b, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);

  ASSERT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
      tab_strip_model->GetTabAtIndex(0), TabStripModel::CommandAddToSplit));
  tab_strip_model->ExecuteContextMenuCommand(tab_strip_model->GetTabAtIndex(0),
                                             TabStripModel::CommandAddToSplit);

  // Both should be visible
  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/0, /*visible=*/true);
  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/1, /*visible=*/true);

  // Close IRM on active tab (Tab B)
  CloseImmersiveUI(
      ReadAnythingController::From(tab_strip_model->GetActiveTab()),
      ReadAnythingCloseReason::kClosedByUser);

  // Verify Tab B IRM closed
  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/1, /*visible=*/false);

  // Verify Tab A IRM still open
  ASSERT_TRUE(GetImmersiveOverlayForTab(0)->GetVisible());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CloseTabWithIrmInSplitView_ClosesIrm) {
  // Setup 2 tabs
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  // Tab B is active
  ASSERT_EQ(2, tab_strip_model->count());
  ASSERT_EQ(1, tab_strip_model->active_index());
  content::WaitForLoadStop(tab_strip_model->GetWebContentsAt(1));

  tabs::TabInterface* tab_b = tab_strip_model->GetActiveTab();

  ReadAnythingController* ra_controller_tab_b =
      ReadAnythingController::From(tab_b);
  ASSERT_TRUE(ra_controller_tab_b);

  // Open IRM on Tab B.
  ShowImmersiveUI(ra_controller_tab_b, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify IRM is shown.
  AssertOverlayVisibility(/*visible=*/true);

  // Add Tab A (index 0) to split view with current window (Tab B).
  // This simulates right-clicking Tab A and selecting "Add to split view".
  EXPECT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
      tab_strip_model->GetTabAtIndex(0), TabStripModel::CommandAddToSplit));
  tab_strip_model->ExecuteContextMenuCommand(tab_strip_model->GetTabAtIndex(0),
                                             TabStripModel::CommandAddToSplit);
  // Verify split creation
  std::optional<split_tabs::SplitTabId> split_id =
      tab_strip_model->GetSplitForTab(1);
  EXPECT_TRUE(split_id.has_value());

  EXPECT_EQ(split_id, tab_strip_model->GetSplitForTab(0));

  // Verify that closing Tab B (the tab with IRM) does not crash
  tab_strip_model->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);

  // Verify Tab B is closed and we only have Tab A left.
  ASSERT_EQ(1, tab_strip_model->count());
  ASSERT_EQ(0, tab_strip_model->active_index());

  // Verify IRM is not shown on the remaining tab (Tab A).
  views::View* overlay_view = GetImmersiveOverlayForTab(0);
  ASSERT_TRUE(overlay_view);
  ASSERT_FALSE(overlay_view->GetVisible());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       FocusInactiveIrmInSplitView_ActivatesTab) {
  // Setup Tab A and open IRM
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());
  tabs::TabInterface* tab_a = tab_strip_model->GetActiveTab();
  ReadAnythingController* controller_a = ReadAnythingController::From(tab_a);
  ASSERT_TRUE(controller_a);

  ShowImmersiveUI(controller_a, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Add Tab B (becomes active)
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  ASSERT_EQ(2, tab_strip_model->count());
  ASSERT_EQ(1, tab_strip_model->active_index());

  // Add Tab A to split view with current window (Tab B).
  ASSERT_TRUE(tab_strip_model->IsContextMenuCommandEnabled(
      tab_strip_model->GetTabAtIndex(0), TabStripModel::CommandAddToSplit));
  tab_strip_model->ExecuteContextMenuCommand(tab_strip_model->GetTabAtIndex(0),
                                             TabStripModel::CommandAddToSplit);

  // Verify Tab A is not active.
  ASSERT_NE(0, tab_strip_model->active_index());

  // Verify IRM on Tab A is visible (even though it's inactive)
  AwaitAndAssertOverlayVisibilityForTab(/*tab_index=*/0, /*visible=*/true);

  // Simulate focus on the IRM WebView of Tab A.
  views::View* overlay_view_a = GetImmersiveOverlayForTab(0);
  ASSERT_TRUE(overlay_view_a);
  auto* web_view = static_cast<views::WebView*>(overlay_view_a->children()[0]);
  // Trigger the focus callback via RequestFocus.
  web_view->RequestFocus();

  // Verify Tab A becomes active.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip_model->active_index() == 0; }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       FirstTimeOpen_HasFocus) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show immersive mode
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  views::View* overlay_view = GetActiveImmersiveOverlay();
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  auto* web_view = static_cast<views::WebView*>(overlay_view->children()[0]);

  // It should be focused
  EXPECT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest, Reopen_HasFocus) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Show, emit, close
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  views::View* overlay_view = GetActiveImmersiveOverlay();
  ASSERT_TRUE(overlay_view);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  ASSERT_FALSE(overlay_view->GetVisible());

  // Reopen
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  auto* web_view = static_cast<views::WebView*>(overlay_view->children()[0]);

  // It should be focused
  EXPECT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ShowImmersiveFromSidePanel_HasFocus) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // Open Side Panel
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // Show Immersive Mode from Side Panel
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  views::View* overlay_view = GetActiveImmersiveOverlay();
  ASSERT_TRUE(overlay_view);
  auto* web_view = static_cast<views::WebView*>(overlay_view->children()[0]);

  // It should be focused
  EXPECT_TRUE(base::test::RunUntil([&]() { return web_view->HasFocus(); }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       GlueAttachedAndDetachedCorrectly) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Open Side Panel
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);

  // Wait for Side Panel to show
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_contents);

  // Verify Glue is attached
  EXPECT_TRUE(ReadAnythingControllerGlue::FromWebContents(side_panel_contents));
  EXPECT_EQ(controller,
            ReadAnythingControllerGlue::FromWebContents(side_panel_contents)
                ->controller());

  // Close the tab. This destroys ReadAnythingController.
  // We expect no crashes here.
  tab->Close();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    CloseBackgroundTabWithSidePanelOpenOnForegroundTab_DoesNotCrash) {
  // 1. Get the active tab (Tab A) and controller.
  tabs::TabInterface* tab_a = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab_a);
  auto* controller_a = ReadAnythingController::From(tab_a);
  ASSERT_TRUE(controller_a);

  // 2. Open the Reading Mode Side Panel on Tab A.
  ShowSidePanelUI(controller_a, SidePanelOpenTrigger::kAppMenu);

  // 3. Wait for the side panel to be fully visible.
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // 4. Create a new tab (Tab B) in the background.
  chrome::AddTabAt(browser(), GURL("about:blank"), /*index=*/1,
                   /*foreground=*/false);
  tabs::TabInterface* tab_b = browser()->GetTabStripModel()->GetTabAtIndex(1);
  ASSERT_TRUE(tab_b);
  ASSERT_NE(tab_a, tab_b);

  // 5. Close Tab B (the background tab).
  // This triggers a scenario that previously crashed (where Tab B deregistered
  // its entry, but the SidePanelCoordinator sees the side panel is open for Tab
  // A and tries to close it, iterating over all tabs including the one being
  // destroyed).
  tab_b->Close();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    OnDiscardContents_BackgroundTabWithSidePanelOpen_DoesNotCrash) {
  // Open Side Panel on the first tab
  tabs::TabInterface* tab1 = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab1);
  auto* controller = ReadAnythingController::From(tab1);
  ASSERT_TRUE(controller);

  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);

  // Wait for Side Panel to be visible.
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // Initial state check
  content::WebContents* old_contents = tab1->GetContents();
  ASSERT_EQ(controller->web_contents(), old_contents);

  // Open a new tab and switch to it, to background the original tab
  chrome::AddTabAt(browser(), GURL("about:blank"), 1, true);
  ASSERT_NE(browser()->GetTabStripModel()->GetActiveTab(), tab1);

  // Discard the original, now backgrounded tab.
  std::unique_ptr<content::WebContents> new_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  content::WebContents* new_contents_ptr = new_contents.get();

  browser()->GetTabStripModel()->DiscardWebContents(old_contents,
                                                    std::move(new_contents));

  // Verify original controller is observing the new contents
  EXPECT_EQ(controller->web_contents(), new_contents_ptr);

  // Verify that the new contents can be navigated without crashing the
  // controllers
  ASSERT_TRUE(content::NavigateToURL(new_contents_ptr, GURL("about:blank")));
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingControllerBrowserTest,
    OnDiscardContents_BackgroundTabWithImmersiveOpen_DoesNotCrash) {
  // Open Immersive on the first tab
  tabs::TabInterface* tab1 = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab1);
  auto* controller = ReadAnythingController::From(tab1);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kAppMenu);

  // Wait for IRM to be visible.
  views::View* overlay_view = GetImmersiveOverlayForTab(0);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(overlay_view->GetVisible());
  ASSERT_FALSE(overlay_view->children().empty());

  // Open a new tab and switch to it, to background the original tab
  chrome::AddTabAt(browser(), GURL("about:blank"), 1, true);
  ASSERT_NE(browser()->GetTabStripModel()->GetActiveTab(), tab1);

  // Discard the original, now backgrounded tab.
  std::unique_ptr<content::WebContents> new_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  content::WebContents* new_contents_ptr = new_contents.get();

  browser()->GetTabStripModel()->DiscardWebContents(tab1->GetContents(),
                                                    std::move(new_contents));

  // Verify that the new contents can be navigated without crashing the
  // controllers
  ASSERT_TRUE(content::NavigateToURL(new_contents_ptr, GURL("about:blank")));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       OnSoftNavigation_ClosesImmersiveUI) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Navigate to initial page
  GURL url("about:blank");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Show Immersive UI
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);

  // Perform soft navigation
  controller->OnSoftNavigation();

  // Verify Immersive UI is closed
  AwaitAndAssertOverlayVisibility(/*visible=*/false);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       SoftNavigation_ClosesImmersiveUI_EndToEnd) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Load the test page
  auto waiter = std::make_unique<page_load_metrics::PageLoadMetricsTestWaiter>(
      tab->GetContents());
  waiter->AddPageExpectation(
      page_load_metrics::PageLoadMetricsTestWaiter::TimingField::kLoadEvent);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL(
                     "/page_load_metrics/soft_navigation.html")));
  waiter->Wait();

  // Show Immersive
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  AssertOverlayVisibility(/*visible=*/true);

  // First soft navigation: click on the soft navigation trigger
  waiter->AddSoftNavigationCountExpectation(1);
  // Wait for the main frame to be ready for input to avoid flakiness.
  content::WaitForHitTestData(tab->GetContents()->GetPrimaryMainFrame());
  content::MainThreadFrameObserver frame_observer(
      tab->GetContents()->GetPrimaryMainFrame()->GetRenderWidgetHost());
  frame_observer.Wait();

  content::SimulateMouseClickOrTapElementWithId(tab->GetContents(), "button");
  waiter->Wait();

  // Verify Immersive is closed
  AwaitAndAssertOverlayVisibility(/*visible=*/false);
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kController);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       RemembersLastOpenedPresentation) {
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ReadAnythingController::From(tab);
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  auto* side_panel_ui = SidePanelUI::From(browser());

  // 1. Initial state should be immersive (default).
  EXPECT_EQ(
      prefs->GetInteger(
          prefs::kAccessibilityReadAnythingLastOpenedPresentationState),
      static_cast<int>(
          read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay));

  // 2. Open IRM.
  ShowUI(controller);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  // 3. Toggle to Side Panel.
  TogglePresentation(controller, /*is_user_initiated= */ true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  // 4. Preference should now be Side Panel.
  EXPECT_EQ(prefs->GetInteger(
                prefs::kAccessibilityReadAnythingLastOpenedPresentationState),
            static_cast<int>(
                read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel));

  // 5. Close Reading Mode.
  CloseSidePanelUI(controller, ReadAnythingCloseReason::kClosedByUser);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));

  // 6. Open Reading Mode again using ShowUI.
  ShowUI(controller);

  // 7. It should open in Side Panel.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  // 8. Toggle back to Immersive.
  TogglePresentation(controller, /*is_user_initiated=*/true);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  // 9. Preference should now be Immersive.
  EXPECT_EQ(
      prefs->GetInteger(
          prefs::kAccessibilityReadAnythingLastOpenedPresentationState),
      static_cast<int>(
          read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay));

  // 10. Close and reopen.
  CloseImmersiveUI(controller, ReadAnythingCloseReason::kClosedByUser);
  AwaitAndAssertOverlayVisibility(/*visible=*/false);
  ShowUI(controller);

  // 11. It should open in Immersive.
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  EXPECT_EQ(controller->GetWebUiOwner(),
            read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CompromisedIRMRendererBypassesPopupBlocker) {
  // User navigates to an attacker page and opens IRM on it.
  GURL attacker_page = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), attacker_page));
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ReadAnythingController::From(tab);
  CHECK(controller);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(true);
  content::WebContents* irm_contents = GetImmersiveWebContents();
  CHECK(irm_contents);
  EXPECT_TRUE(content::WaitForLoadStop(irm_contents));
  content::RenderFrameHost* irm_rfh = irm_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(irm_rfh);
  // Verify the exploit precondition: the IRM frame has a WebUI controller. This
  // causes Navigator::RequestOpenURL to force is_renderer_initiated=false,
  // making the downstream navigation pipeline trust the spoofed user gesture.
  ASSERT_NE(nullptr, irm_rfh->GetWebUI());

  const int tabs_before = browser()->GetTabStripModel()->count();
  ASSERT_EQ(1, tabs_before);

  // Simulate a compromised renderer sending OpenURL IPCs with a spoofed user
  // gesture. We primarily use NEW_BACKGROUND_TAB to ensure the WebUI remains
  // foregrounded and attached while we simulate multiple rapid requests, and
  // finish with one NEW_FOREGROUND_TAB to show both dispositions are handled.
  // Our OpenURLFromTab delegate should evaluate the request against the lack
  // of actual transient user activation, strip the spoofed gesture, and cause
  // the popup blocker to block the requests.
  GURL popup_target = embedded_test_server()->GetURL("/title2.html");
  constexpr int kSpam = 3;
  for (int i = 0; i < kSpam; ++i) {
    ui::mojom::WindowOpenDisposition d =
        (i < kSpam - 1) ? ui::mojom::WindowOpenDisposition::kNewBackgroundTab
                        : ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    content::PwnOpenURLWithDisposition(irm_rfh, popup_target, d,
                                       /*user_gesture=*/true);
  }

  EXPECT_EQ(tabs_before, browser()->GetTabStripModel()->count());

  // Assert the popups were explicitly caught and blocked.
  auto* popup_blocker = blocked_content::PopupBlockerTabHelper::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(popup_blocker);
  EXPECT_EQ(static_cast<size_t>(kSpam), popup_blocker->GetBlockedPopupsCount());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CompromisedIRMRendererNavigatesActiveTab) {
  GURL attacker_page = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), attacker_page));
  content::WebContents* active_tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(attacker_page, active_tab->GetLastCommittedURL());

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ReadAnythingController::From(tab);
  CHECK(controller);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(true);
  content::WebContents* irm_contents = GetImmersiveWebContents();
  CHECK(irm_contents);
  EXPECT_TRUE(content::WaitForLoadStop(irm_contents));
  content::RenderFrameHost* irm_rfh = irm_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(irm_rfh);

  GURL evil_target = embedded_test_server()->GetURL("/title2.html");
  ASSERT_NE(evil_target, active_tab->GetLastCommittedURL());

  // Simulate a compromised renderer sending an OpenURL IPC with a spoofed user
  // gesture and a CURRENT_TAB disposition to hijack the active tab.
  content::PwnOpenURLWithDisposition(
      irm_rfh, evil_target, ui::mojom::WindowOpenDisposition::kCurrentTab,
      /*user_gesture=*/true);

  // The active tab was not hijacked. The navigation was converted to a
  // popup and blocked.
  EXPECT_EQ(attacker_page, active_tab->GetLastCommittedURL());

  auto* popup_blocker =
      blocked_content::PopupBlockerTabHelper::FromWebContents(active_tab);
  ASSERT_TRUE(popup_blocker);
  EXPECT_EQ(1u, popup_blocker->GetBlockedPopupsCount());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CompromisedSidePanelRendererBypassesPopupBlocker) {
  // Precondition: user navigates to an attacker page and opens the side panel
  // on it.
  GURL attacker_page = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), attacker_page));
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ReadAnythingController::From(tab);
  CHECK(controller);

  auto* side_panel_ui = SidePanelUI::From(browser());
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  CHECK(side_panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(side_panel_contents));
  content::RenderFrameHost* side_panel_rfh =
      side_panel_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(side_panel_rfh);

  // Verify the exploit precondition: the side panel frame has a WebUI
  // controller. This causes Navigator::RequestOpenURL to force
  // is_renderer_initiated=false, making the downstream navigation pipeline
  // trust the spoofed user gesture.
  ASSERT_NE(nullptr, side_panel_rfh->GetWebUI());

  const int tabs_before = browser()->GetTabStripModel()->count();
  ASSERT_EQ(1, tabs_before);

  // Simulate a compromised renderer sending OpenURL IPCs with a spoofed user
  // gesture. We primarily use NEW_BACKGROUND_TAB to ensure the WebUI remains
  // foregrounded and attached while we simulate multiple rapid requests, and
  // finish with one NEW_FOREGROUND_TAB to show both dispositions are handled.
  // Our OpenURLFromTab delegate should evaluate the request against the lack
  // of actual transient user activation, strip the spoofed gesture, and cause
  // the popup blocker to block the requests.
  GURL popup_target = embedded_test_server()->GetURL("/title2.html");
  constexpr int kSpam = 3;
  for (int i = 0; i < kSpam; ++i) {
    ui::mojom::WindowOpenDisposition d =
        (i < kSpam - 1) ? ui::mojom::WindowOpenDisposition::kNewBackgroundTab
                        : ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    content::PwnOpenURLWithDisposition(side_panel_rfh, popup_target, d,
                                       /*user_gesture=*/true);
  }

  const int tabs_after = browser()->GetTabStripModel()->count();
  EXPECT_EQ(tabs_before, tabs_after);

  // Assert the popups were explicitly caught and blocked.
  auto* popup_blocker = blocked_content::PopupBlockerTabHelper::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(popup_blocker);
  EXPECT_EQ(static_cast<size_t>(kSpam), popup_blocker->GetBlockedPopupsCount());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CompromisedSidePanelRendererNavigatesActiveTab) {
  GURL attacker_page = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), attacker_page));
  content::WebContents* active_tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(attacker_page, active_tab->GetLastCommittedURL());

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  auto* controller = ReadAnythingController::From(tab);
  CHECK(controller);

  auto* side_panel_ui = SidePanelUI::From(browser());
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  CHECK(side_panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(side_panel_contents));
  content::RenderFrameHost* side_panel_rfh =
      side_panel_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(side_panel_rfh);

  GURL evil_target = embedded_test_server()->GetURL("/title2.html");
  ASSERT_NE(evil_target, active_tab->GetLastCommittedURL());

  // Simulate a compromised renderer sending an OpenURL IPC with a spoofed user
  // gesture and a CURRENT_TAB disposition to hijack the active tab.
  content::PwnOpenURLWithDisposition(
      side_panel_rfh, evil_target,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      /*user_gesture=*/true);

  // The active tab was not hijacked. The navigation was converted to a
  // popup and blocked.
  EXPECT_EQ(attacker_page, active_tab->GetLastCommittedURL());

  auto* popup_blocker =
      blocked_content::PopupBlockerTabHelper::FromWebContents(active_tab);
  ASSERT_TRUE(popup_blocker);
  EXPECT_EQ(1u, popup_blocker->GetBlockedPopupsCount());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       ImmersiveModeCloseRestoresFocus) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/select.html")));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  // Ensure the main page has focus initially.
  tab->GetContents()->Focus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsFocusOnMainPage(); }));

  // Open reading mode.
  chrome::ExecuteCommand(browser(), IDC_SHOW_READING_MODE_KEYBOARD);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // Verify that the WebUI owner is the immersive overlay.
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);

  // Verify focus is not in the main page.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !IsFocusOnMainPage(); }));

  // Close reading mode.
  chrome::ExecuteCommand(browser(), IDC_SHOW_READING_MODE_KEYBOARD);
  AwaitAndAssertOverlayVisibility(/*visible=*/false);

  // Verify focus has return to the main page.
  EXPECT_TRUE(base::test::RunUntil([&]() { return IsFocusOnMainPage(); }));
}

// Reading Mode creates a single WebUIContentsWrapper from whichever
// presentation opens first, so both creation orders are covered here.
// `OpenedInImmersiveFirst` is the case that regressed: without setting the
// embedding context at creation it fails with a null tab and browser window.
// `OpenedInSidePanelFirst` guards the path that `SidePanelWebUIView` already
// handles, confirming the extra call does not disturb it.
IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       EmbeddingContextSet_OpenedInImmersiveFirst) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip_model->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // 1. Open in immersive mode and verify context.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  content::WebContents* irm_contents = GetImmersiveWebContents();
  ASSERT_TRUE(irm_contents);
  EXPECT_EQ(webui::GetTabInterface(irm_contents), tab);
  EXPECT_EQ(webui::GetBrowserWindowInterface(irm_contents),
            tab->GetBrowserWindowInterface());

  // 2. Toggle to side panel and verify context remains valid.
  TogglePresentation(controller, /*is_user_initiated=*/true);
  AssertOverlayVisibility(/*visible=*/false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_contents);
  EXPECT_EQ(webui::GetTabInterface(side_panel_contents), tab);
  EXPECT_EQ(webui::GetBrowserWindowInterface(side_panel_contents),
            tab->GetBrowserWindowInterface());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       EmbeddingContextSet_OpenedInSidePanelFirst) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip_model->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // 1. Open in the side panel and verify context.
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_contents);
  EXPECT_EQ(webui::GetTabInterface(side_panel_contents), tab);
  EXPECT_EQ(webui::GetBrowserWindowInterface(side_panel_contents),
            tab->GetBrowserWindowInterface());

  // 2. Toggle to immersive mode and verify context remains valid. The same
  // WebContents is reused, so the context set at creation must survive the
  // handoff between host views.
  TogglePresentation(controller, /*is_user_initiated=*/true);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  content::WebContents* irm_contents = GetImmersiveWebContents();
  ASSERT_TRUE(irm_contents);
  EXPECT_EQ(irm_contents, side_panel_contents);
  EXPECT_EQ(webui::GetTabInterface(irm_contents), tab);
  EXPECT_EQ(webui::GetBrowserWindowInterface(irm_contents),
            tab->GetBrowserWindowInterface());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       PresentationTogglingTeardownSafeAndConsistent) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip_model->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // 1. Show in immersive mode:
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  // 2. Toggle to side panel mode:
  TogglePresentation(controller, /*is_user_initiated=*/true);
  AssertOverlayVisibility(/*visible=*/false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  ASSERT_TRUE(GetSidePanelWebContents());

  auto* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
  auto* content_parent = side_panel->GetContentParentView();
  ASSERT_FALSE(content_parent->children().empty());
  auto* side_panel_view =
      static_cast<ReadAnythingSidePanelWebView*>(content_parent->children()[0]);
  ASSERT_TRUE(side_panel_view->contents_wrapper());
  EXPECT_EQ(side_panel_view->contents_wrapper()->GetHost().get(),
            side_panel_view);

  // 3. Verify TakeContentsWrapper() immediately clears `host_` even while
  // `side_panel_view` is still alive (e.g. during animated side panel close
  // between OnEntryWillHide and OnEntryHidden). Without SetHost(nullptr) in
  // TakeContentsWrapper(), GetHost() would still point to `side_panel_view`.
  auto wrapper = side_panel_view->TakeContentsWrapper();
  ASSERT_TRUE(wrapper);
  EXPECT_FALSE(wrapper->GetHost());

  // Return ownership to the controller and transition back to immersive mode.
  controller->TransferWebUiOwnership(
      ReadAnythingContentsWrapper(std::move(wrapper)),
      ReadAnythingController::WebUiOwner::kSidePanel);
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/true);
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       CrashedRendererTeardownClearsHostWithoutCrash) {
  content::ScopedAllowRendererCrashes allow_renderer_crashes;
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  tabs::TabInterface* tab = tab_strip_model->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);
  auto* side_panel_ui = SidePanelUI::From(browser());

  // 1. Crash the Reading Mode renderer while in Immersive Mode. This triggers
  // OnRendererCrashed() -> CloseImmersiveUI() ->
  // ReadAnythingImmersiveWebView::CloseAndTakeContentsWrapper() ->
  // SetHost(nullptr) while web_contents()->IsCrashed() is true.
  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);
  content::WebContents* immersive_contents = GetImmersiveWebContents();
  ASSERT_TRUE(immersive_contents);
  content::WaitForLoadStop(immersive_contents);

  {
    content::RenderProcessHostWatcher crash_observer(
        immersive_contents,
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    immersive_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(
        /*exit_code=*/1);
    crash_observer.Wait();
  }
  ASSERT_TRUE(immersive_contents->IsCrashed());
  AwaitAndAssertOverlayVisibility(/*visible=*/false);

  // 2. Verify that TakeContentsWrapper() directly clears `host_` even
  // when web_contents()->IsCrashed() is true and the view is still alive.
  // With the old `if (!IsCrashed())` check, SetHost(nullptr) was skipped and
  // GetHost() remained non-null while the view was alive.
  auto wrapper = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kImmersiveOverlay);
  content::WebContents* wrapper_contents = wrapper->web_contents();
  content::WaitForLoadStop(wrapper_contents);
  SetWebUiOwner(controller, ReadAnythingController::WebUiOwner::kController);
  auto immersive_view = std::make_unique<ReadAnythingImmersiveWebView>(
      base::DoNothing(), std::move(wrapper).release());
  {
    content::RenderProcessHostWatcher crash_observer(
        wrapper_contents,
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    wrapper_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(
        /*exit_code=*/1);
    crash_observer.Wait();
  }
  ASSERT_TRUE(wrapper_contents->IsCrashed());

  auto taken_wrapper = immersive_view->TakeContentsWrapper();
  ASSERT_TRUE(taken_wrapper);
  EXPECT_TRUE(taken_wrapper->web_contents()->IsCrashed());
  EXPECT_FALSE(taken_wrapper->GetHost());

  // 3. Crash the Reading Mode renderer while in Side Panel Mode. This triggers
  // OnRendererCrashed() -> CloseSidePanelUI() ->
  // ReadAnythingSidePanelWebView::TakeContentsWrapper() -> SetHost(nullptr)
  // while web_contents()->IsCrashed() is true.
  controller->RecreateWebUIWrapper();
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  content::WebContents* side_panel_contents = GetSidePanelWebContents();
  ASSERT_TRUE(side_panel_contents);
  content::WaitForLoadStop(side_panel_contents);

  {
    content::RenderProcessHostWatcher crash_observer(
        side_panel_contents,
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    side_panel_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(
        /*exit_code=*/1);
    crash_observer.Wait();
  }
  ASSERT_TRUE(side_panel_contents->IsCrashed());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
}

// Reading Mode's document title is "Reading mode: <tab title>" in IRM, follows
// the tab's title when it changes, and falls back to plain "Reading mode" for a
// page whose title is not forwarded (chrome://).
IN_PROC_BROWSER_TEST_F(ReadAnythingControllerBrowserTest,
                       DocumentTitleFollowsTabTitle) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title2.html")));
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  auto* controller = ReadAnythingController::From(tab);
  ASSERT_TRUE(controller);

  ShowImmersiveUI(controller, ReadAnythingOpenTrigger::kOmniboxChip);
  AwaitAndAssertOverlayVisibility(/*visible=*/true);

  const std::u16string expected_initial_title = l10n_util::GetStringFUTF16(
      IDS_READING_MODE_PAGE_TITLE, u"Title Of Awesomeness");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::WebContents* contents = GetImmersiveWebContents();
    return contents && contents->GetTitle() == expected_initial_title;
  }));
  EXPECT_EQ(content::EvalJs(GetImmersiveWebContents(), "document.title"),
            base::UTF16ToUTF8(expected_initial_title));

  // The tab changes its title while IRM is open.
  const std::u16string updated_title = u"Updated Title";
  content::TitleWatcher title_watcher(tab->GetContents(), updated_title);
  ASSERT_TRUE(
      content::ExecJs(tab->GetContents(),
                      content::JsReplace("document.title = $1;",
                                         base::UTF16ToUTF8(updated_title))));
  ASSERT_EQ(updated_title, title_watcher.WaitAndGetTitle());

  const std::u16string expected_updated_title =
      l10n_util::GetStringFUTF16(IDS_READING_MODE_PAGE_TITLE, updated_title);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::WebContents* contents = GetImmersiveWebContents();
    return contents && contents->GetTitle() == expected_updated_title;
  }));

  // chrome:// titles are not forwarded to the untrusted WebUI, even though the
  // tab has one. The navigation closes IRM, so check in the side panel.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));
  ASSERT_FALSE(tab->GetContents()->GetTitle().empty());
  ShowSidePanelUI(controller, SidePanelOpenTrigger::kAppMenu);
  const std::u16string expected_plain_title =
      l10n_util::GetStringUTF16(IDS_READING_MODE_TITLE);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return SidePanelUI::From(browser())->IsSidePanelEntryShowing(
               SidePanelEntryKey(SidePanelEntryId::kReadAnything)) &&
           GetSidePanelWebContents() &&
           GetSidePanelWebContents()->GetTitle() == expected_plain_title;
  }));
}
