// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/dialog_model.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

using read_anything::mojom::ReadAnythingOpenTrigger;

namespace {
constexpr char kDocumentWithNamedElement[] = "/select.html";
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kReadAnythingWebContentsId);
}  // namespace

class MockReadAnythingLifecycleObserver : public ReadAnythingLifecycleObserver {
 public:
  MOCK_METHOD(void,
              Activate,
              (bool active,
               ReadAnythingOpenTrigger,
               std::optional<base::TimeDelta>),
              (override));
  MOCK_METHOD(void, OnDestroyed, (), (override));
};

class ReadAnythingSidePanelControllerTest : public InProcessBrowserTest {
 public:
  void TearDownOnMainThread() override {
    RemoveObserver(&read_anything_observer_);
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void AddObserver(ReadAnythingLifecycleObserver* observer) {
    ReadAnythingController::From(browser()->GetActiveTabInterface())
        ->AddObserver(observer);
  }
  void RemoveObserver(ReadAnythingLifecycleObserver* observer) {
    ReadAnythingController::From(browser()->GetActiveTabInterface())
        ->RemoveObserver(observer);
  }

 protected:
  MockReadAnythingLifecycleObserver read_anything_observer_;
};

IN_PROC_BROWSER_TEST_F(ReadAnythingSidePanelControllerTest,
                       RegisterReadAnythingEntry) {
  // The tab should have a read anything entry in its side panel.
  EXPECT_EQ(SidePanelRegistry::From(browser()->GetActiveTabInterface())
                ->GetEntryForKey(
                    SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything))
                ->key()
                .id(),
            SidePanelEntry::Id::kReadAnything);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingSidePanelControllerTest,
                       OnEntryShown_ActivateObservers) {
  AddObserver(&read_anything_observer_);
  SidePanelEntry* entry =
      SidePanelRegistry::From(browser()->GetActiveTabInterface())
          ->GetEntryForKey(
              SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything));
  entry->set_last_open_trigger(SidePanelOpenTrigger::kReadAnythingOmniboxChip);

  EXPECT_CALL(read_anything_observer_,
              Activate(true, ReadAnythingOpenTrigger::kOmniboxChip, testing::_))
      .Times(1);
  entry->OnEntryShown();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingSidePanelControllerTest,
                       OnEntryHidden_ActivateObservers) {
  AddObserver(&read_anything_observer_);
  SidePanelEntry* entry =
      SidePanelRegistry::From(browser()->GetActiveTabInterface())
          ->GetEntryForKey(
              SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything));

  EXPECT_CALL(read_anything_observer_,
              Activate(false, ReadAnythingOpenTrigger::kUnknown, testing::_))
      .Times(1);
  entry->OnEntryHidden(SidePanelEntryHideReason::kSidePanelClosed);
}

class ReadAnythingSidePanelControllerInteractiveTest
    : public InteractiveBrowserTest {
 public:
  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    ReadAnythingController::SetFreezeEmptyStateOnCreationForTesting(true);
    InteractiveBrowserTest::SetUp();
  }
  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    embedded_test_server()->StartAcceptingConnections();
  }
  void TearDownOnMainThread() override {
    EXPECT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
    ReadAnythingController::SetFreezeEmptyStateOnCreationForTesting(false);
    InteractiveBrowserTest::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingSidePanelControllerInteractiveTest,
    OpenImmersiveChangeToSidePanelAndCloseWithKeyboardShortcut) {
  ui::Accelerator reading_mode_accelerator;
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
      IDC_SHOW_READING_MODE_KEYBOARD, &reading_mode_accelerator));

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kReadingModeWebContentsId);
  RunTestSequence(
      InstrumentTab(kActiveTab),
      // Use a page with content. On an empty page, Reading Mode switches from
      // the immersive overlay to the side panel on its own.
      NavigateWebContents(
          kActiveTab, embedded_test_server()->GetURL("/long_text_page.html")),

      // Use the keyboard shortcut command to open the immersive overlay
      SendAccelerator(kBrowserViewElementId, reading_mode_accelerator),

      // Verify that the WebUI owner is the immersive overlay
      CheckResult(
          [this]() {
            return ReadAnythingController::From(
                       browser()->GetTabStripModel()->GetActiveTab())
                ->GetWebUiOwner();
          },
          ReadAnythingController::WebUiOwner::kImmersiveOverlay),

      // Change presentation to Side Panel the same way Reading Mode's
      // presentation menu does.
      InAnyContext(WaitForShow(kReadAnythingSettingsButtonElementId)),
      InSameContext(InstrumentWebContentsContaining(
          kReadingModeWebContentsId, kReadAnythingSettingsButtonElementId)),
      InAnyContext(ExecuteJs(kReadingModeWebContentsId,
                             "() => chrome.readingMode.togglePresentation()")
                       .SetMustRemainVisible(false)),
      WaitForShow(kSidePanelElementId),

      // Verify that the WebUI owner is the side panel
      CheckResult(
          [this]() {
            return ReadAnythingController::From(
                       browser()->GetTabStripModel()->GetActiveTab())
                ->GetWebUiOwner();
          },
          ReadAnythingController::WebUiOwner::kSidePanel),

      // Use the keyboard shortcut command again to close the side panel
      SendAccelerator(kBrowserViewElementId, reading_mode_accelerator),
      WaitForHide(kSidePanelElementId),

      // Verify that the WebUI owner returned to ReadAnythingController
      CheckResult(
          [this]() {
            return ReadAnythingController::From(
                       browser()->GetTabStripModel()->GetActiveTab())
                ->GetWebUiOwner();
          },
          ReadAnythingController::WebUiOwner::kController));
}

class ReadAnythingSidePanelInteractiveTest
    : public ReadAnythingSidePanelControllerInteractiveTest {
 public:
  ReadAnythingSidePanelInteractiveTest() {
    feature_list_.InitAndEnableFeature(features::kReadAnythingImprovedUi);
  }
  ~ReadAnythingSidePanelInteractiveTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for https://crbug.com/557055820.
// Verifies that the "toggle images" menu button toggles the value in prefs.
IN_PROC_BROWSER_TEST_F(ReadAnythingSidePanelInteractiveTest, ToggleImages) {
  ui::Accelerator reading_mode_accelerator;
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
      IDC_SHOW_READING_MODE_KEYBOARD, &reading_mode_accelerator));

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);

  auto* const prefs = browser()->GetProfile()->GetPrefs();
  const bool old_setting =
      prefs->GetBoolean(prefs::kAccessibilityReadAnythingImagesEnabled);

  const DeepQuery kSettingsButtonQuery{"read-anything-app",
                                       "read-anything-toolbar", "#more"};
  const DeepQuery kMediaMenuQuery{"read-anything-app", "read-anything-toolbar",
                                  "settings-menu", "#media"};
  const DeepQuery kToggleImagesQuery{"read-anything-app",
                                     "read-anything-toolbar", "media-menu",
                                     "#images-toggle-button"};

  RunTestSequence(
      InstrumentTab(kActiveTab),
      NavigateWebContents(kActiveTab, embedded_test_server()->GetURL(
                                          kDocumentWithNamedElement)),

      // Show Read Anything side panel.
      Do([this]() {
        read_anything::ReadAnythingEntryPointController::ShowUI(
            browser(), ReadAnythingOpenTrigger::kOmniboxChip,
            read_anything::ReadAnythingEntryPointController::Presentation::
                kSidePanel);
      }),
      WaitForShow(kSidePanelElementId),
      // This is an element in the page.
      InAnyContext(WaitForShow(kReadAnythingSettingsButtonElementId)),
      InSameContext(InstrumentWebContentsContaining(
          kReadAnythingWebContentsId, kReadAnythingSettingsButtonElementId)),
      InAnyContext(
          WaitForElementVisible(kReadAnythingWebContentsId,
                                kSettingsButtonQuery),
          ClickElement(kReadAnythingWebContentsId, kSettingsButtonQuery),
          WaitForElementVisible(kReadAnythingWebContentsId, kMediaMenuQuery),
          ClickElement(kReadAnythingWebContentsId, kMediaMenuQuery),
          WaitForElementVisible(kReadAnythingWebContentsId, kToggleImagesQuery),
          ClickElement(kReadAnythingWebContentsId, kToggleImagesQuery),
          PollUntil(
              [prefs, old_setting]() {
                return prefs->GetBoolean(
                           prefs::kAccessibilityReadAnythingImagesEnabled) !=
                       old_setting;
              },
              "Wait for setting to change.")));
}

// Regression test for https://crbug.com/584659589.
// Closing a tab in an inactive browser window while Immersive Reading Mode is
// open should not crash when tearing down TabFeatures.
IN_PROC_BROWSER_TEST_F(ReadAnythingSidePanelControllerInteractiveTest,
                       CloseTabWithImmersiveUIOpenInInactiveBrowser) {
  ui::Accelerator reading_mode_accelerator;
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
      IDC_SHOW_READING_MODE_KEYBOARD, &reading_mode_accelerator));

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  RunTestSequence(
      InstrumentTab(kActiveTab),
      // Use a page with content. On an empty page, Reading Mode switches from
      // the immersive overlay to the side panel on its own.
      NavigateWebContents(
          kActiveTab, embedded_test_server()->GetURL("/long_text_page.html")),

      // Open the immersive overlay and wait for it to show.
      SendAccelerator(kBrowserViewElementId, reading_mode_accelerator),
      InAnyContext(WaitForShow(kReadAnythingSettingsButtonElementId)),
      CheckResult(
          [this]() {
            return ReadAnythingController::From(
                       browser()->GetTabStripModel()->GetActiveTab())
                ->GetWebUiOwner();
          },
          ReadAnythingController::WebUiOwner::kImmersiveOverlay));

  // Wait for ReadAnythingImmersiveOverlayView::OnShowUI() to finish showing and
  // focusing the immersive overlay before creating and activating the second
  // browser window; otherwise OnShowUI()'s asynchronous RequestFocus() can
  // re-activate the first browser window after the second browser is created.
  views::View* overlay_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetContentsContainerViewFor(
              browser()->GetTabStripModel()->GetActiveWebContents())
          ->GetViewByID(VIEW_ID_READ_ANYTHING_OVERLAY);
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return overlay_view->GetVisible(); }));

  // Open and activate a second browser window so that the first browser window
  // becomes inactive (and on macOS, AppController's TabMenuBridge points to the
  // second browser's TabStripModel).
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(second_browser));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return second_browser->GetWindow()->IsActive() &&
           !browser()->GetWindow()->IsActive();
  }));

  // Close all tabs in the first (now inactive) browser window while Immersive
  // Reading Mode is still showing.
  browser()->GetTabStripModel()->CloseAllTabs();
}

// Regression test for https://crbug.com/481315131.
// Closing a tab-modal dialog attached to the covered tab while Immersive
// Reading Mode is open should return focus to Immersive Reading Mode rather
// than leaving it on the covered, accessibility-disconnected page.
IN_PROC_BROWSER_TEST_F(ReadAnythingSidePanelControllerInteractiveTest,
                       TabModalDialogCloseRestoresFocusToImmersiveOverlay) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/long_text_page.html")));

  // Open Immersive Reading Mode and wait for focus to land on IRM rather than
  // the covered page.
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  content::WebContents* tab_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  views::View* overlay_view =
      browser_view->GetContentsContainerViewFor(tab_contents)
          ->GetViewByID(VIEW_ID_READ_ANYTHING_OVERLAY);
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return overlay_view->GetVisible(); }));

  ASSERT_FALSE(overlay_view->children().empty());
  auto* immersive_web_view =
      views::AsViewClass<views::WebView>(overlay_view->children()[0]);
  ASSERT_TRUE(immersive_web_view);
  content::WebContents* irm_contents = immersive_web_view->web_contents();
  ASSERT_TRUE(irm_contents);

  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return irm_contents->GetPrimaryMainFrame()->IsFocused() &&
           focus_manager->GetFocusedView() == immersive_web_view;
  }));
  ASSERT_FALSE(tab_contents->GetPrimaryMainFrame()->IsFocused());

  // Show a tab-modal dialog attached to the covered tab and wait for it to take
  // focus.
  views::Widget* dialog_widget =
      constrained_window::ShowWebModal(ui::DialogModel::Builder()
                                           .SetTitle(u"Test dialog")
                                           .AddOkButton(base::DoNothing())
                                           .Build(),
                                       tab_contents);
  ASSERT_TRUE(dialog_widget);
  dialog_widget->SetVisibilityChangedAnimationsEnabled(false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    views::FocusManager* dialog_focus_manager =
        dialog_widget->GetFocusManager();
    views::View* focused =
        dialog_focus_manager ? dialog_focus_manager->GetFocusedView() : nullptr;
    return focused && dialog_widget->GetRootView()->Contains(focused);
  }));

  // Close the dialog and verify focus returns to IRM rather than the covered
  // page.
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
    dialog_widget->Close();
    destroyed_waiter.Wait();
  }

  EXPECT_TRUE(overlay_view->GetVisible());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return irm_contents->GetPrimaryMainFrame()->IsFocused(); }));
  EXPECT_EQ(focus_manager->GetFocusedView(), immersive_web_view);
  EXPECT_FALSE(tab_contents->GetPrimaryMainFrame()->IsFocused());
}
