// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extensions_toolbar_button.h"

#include "base/test/bind.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_coordinator.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_delegate_desktop.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_view.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_browsertest.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_desktop.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/test_extension_dir.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"

namespace {

void ActivateMenuButton(ExtensionsToolbarButton* button) {
  static_cast<views::MenuButtonController*>(button->button_controller())
      ->Activate(nullptr);
}

}  // namespace

class ExtensionsToolbarButtonBrowserTest : public ExtensionsToolbarBrowserTest {
 public:
  ExtensionsToolbarButtonBrowserTest();
  ~ExtensionsToolbarButtonBrowserTest() override = default;
  ExtensionsToolbarButtonBrowserTest(
      const ExtensionsToolbarButtonBrowserTest&) = delete;
  ExtensionsToolbarButtonBrowserTest& operator=(
      const ExtensionsToolbarButtonBrowserTest&) = delete;

  ExtensionsMenuCoordinator* extensions_coordinator();

  void ClickExtensionsButton();
};

ExtensionsToolbarButtonBrowserTest::ExtensionsToolbarButtonBrowserTest()
    : ExtensionsToolbarBrowserTest(
          /*enabled_features=*/{extensions_features::
                                    kExtensionsMenuAccessControl},
          /*disabled_features=*/{features::kWebUIExtensionsContainer}) {}

ExtensionsMenuCoordinator*
ExtensionsToolbarButtonBrowserTest::extensions_coordinator() {
  return extensions_container()->GetExtensionsMenuCoordinatorForTesting();
}

void ExtensionsToolbarButtonBrowserTest::ClickExtensionsButton() {
  ExtensionsToolbarButton* extensions_button =
      extensions_container()->GetExtensionsButton();
  ClickButton(extensions_button);
  LayoutContainerIfNecessary();
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarButtonBrowserTest, ButtonOpensMenu) {
  InstallExtension("Extension");

  const GURL url("http://www.example.com");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  WaitForAnimation();
  EXPECT_FALSE(extensions_coordinator()->IsShowing());

  ClickExtensionsButton();
  EXPECT_TRUE(extensions_coordinator()->IsShowing());

  ClickExtensionsButton();
  EXPECT_FALSE(extensions_coordinator()->IsShowing());

  // Reopen immediately before the asynchronous widget close task runs.
  extensions_button()->ToggleExtensionsMenu();
  EXPECT_TRUE(extensions_coordinator()->IsShowing());
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarButtonBrowserTest,
                       ButtonDismissesMenuClosingOnFocusLoss) {
  InstallExtension("Extension");

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("http://www.example.com")));
  WaitForAnimation();

  ClickExtensionsButton();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());

  // Clicking the toolbar button after focus-loss deactivation has initiated an
  // asynchronous widget close must dismiss rather than reopen the menu.
  views::Widget* menu_widget =
      extensions_coordinator()->GetExtensionsMenuWidget();
  ASSERT_NE(menu_widget, nullptr);
  menu_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  ClickExtensionsButton();
  EXPECT_FALSE(extensions_coordinator()->IsShowing());
}

// Tests that updating the button state properly modifies the tooltip and
// accessible name.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarButtonBrowserTest, UpdateState) {
  InstallExtension("Extension");

  extensions_button()->UpdateState(
      ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::kDefault);
  EXPECT_EQ(extensions_button()->GetRenderedTooltipText({}),
            l10n_util::GetStringUTF16(IDS_TOOLTIP_EXTENSIONS_BUTTON));
  EXPECT_EQ(extensions_button()->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_ACC_NAME_EXTENSIONS_BUTTON));

  extensions_button()->UpdateState(
      ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::
          kAllExtensionsBlocked);
  EXPECT_EQ(extensions_button()->GetRenderedTooltipText({}),
            l10n_util::GetStringUTF16(
                IDS_TOOLTIP_EXTENSIONS_BUTTON_ALL_EXTENSIONS_BLOCKED));
  EXPECT_EQ(extensions_button()->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(
                IDS_ACC_NAME_EXTENSIONS_BUTTON_ALL_EXTENSIONS_BLOCKED));

  extensions_button()->UpdateState(
      ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::
          kAnyExtensionHasAccess);
  EXPECT_EQ(extensions_button()->GetRenderedTooltipText({}),
            l10n_util::GetStringUTF16(
                IDS_TOOLTIP_EXTENSIONS_BUTTON_ANY_EXTENSION_HAS_ACCESS));
  EXPECT_EQ(extensions_button()->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(
                IDS_ACC_NAME_EXTENSIONS_BUTTON_ANY_EXTENSION_HAS_ACCESS));
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarButtonBrowserTest,
                       CujDismissalEmittedOnToggleAndEscNotProgrammaticHide) {
  InstallExtension("Extension");

  int dismissed_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kExtensionsMenuDismissedEventId, kBrowserViewElementId,
          BrowserElements::From(browser())->GetContext(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { ++dismissed_count; }));

  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  ASSERT_TRUE(extensions_button()->GetExtensionsMenuShowing());
  {
    views::test::WidgetDestroyedWaiter waiter(
        extensions_coordinator()->GetExtensionsMenuWidget());
    ActivateMenuButton(extensions_button());
    LayoutContainerIfNecessary();
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(1, dismissed_count);

  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  {
    views::Widget* widget = extensions_coordinator()->GetExtensionsMenuWidget();
    views::test::WidgetDestroyedWaiter waiter(widget);
    widget->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(2, dismissed_count);

  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  {
    views::test::WidgetDestroyedWaiter waiter(
        extensions_coordinator()->GetExtensionsMenuWidget());
    extensions_coordinator()->Hide();
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(2, dismissed_count);
}

IN_PROC_BROWSER_TEST_F(
    ExtensionsToolbarButtonBrowserTest,
    CujDismissalSuppressedWhenOpeningExtensionSidePanelNotAlreadyOpen) {
  extensions::TestExtensionDir test_dir;
  test_dir.WriteManifest(
      R"({
           "name": "Side Panel Extension",
           "version": "1.0",
           "manifest_version": 3,
           "permissions": ["sidePanel"],
           "side_panel": {"default_path": "panel.html"}
         })");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"), "<body>panel</body>");
  scoped_refptr<const extensions::Extension> extension =
      extensions::ChromeTestExtensionLoader(profile()).LoadExtension(
          test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel_ui);
  side_panel_ui->DisableAnimationsForTesting();
  side_panel_ui->SetNoDelaysForTesting(true);

  const SidePanelEntryKey entry_key(SidePanelEntryId::kExtension,
                                    extension->id());

  int dismissed_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kExtensionsMenuDismissedEventId, kBrowserViewElementId,
          BrowserElements::From(browser())->GetContext(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { ++dismissed_count; }));

  // Opening an extension side panel while the menu is open suppresses
  // `kExtensionsMenuDismissedEventId` on `kLostFocus`.
  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  {
    views::Widget* widget = extensions_coordinator()->GetExtensionsMenuWidget();
    views::test::WidgetDestroyedWaiter waiter(widget);
    side_panel_ui->Show(entry_key);
    ASSERT_EQ(side_panel_ui->GetCurrentEntryId(), SidePanelEntryId::kExtension);
    if (extensions_coordinator()->IsShowing()) {
      widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
    }
    waiter.Wait();
  }
  EXPECT_EQ(0, dismissed_count);

  // When an extension side panel was already open before the menu opened (and
  // no new side panel is opened while the menu is showing), `kLostFocus`
  // still emits `kExtensionsMenuDismissedEventId`.
  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  {
    views::Widget* widget = extensions_coordinator()->GetExtensionsMenuWidget();
    views::test::WidgetDestroyedWaiter waiter(widget);
    widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
    waiter.Wait();
  }
  EXPECT_EQ(1, dismissed_count);
}

IN_PROC_BROWSER_TEST_F(
    ExtensionsToolbarButtonBrowserTest,
    CujDismissalSuppressedWhenLastExtensionRemovedAndEmittedOnCloseButton) {
  scoped_refptr<const extensions::Extension> extension_a =
      InstallExtensionWithHostPermissions("Extension A", {"<all_urls>"});
  ASSERT_TRUE(extension_a);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("http://a.com")));

  int dismissed_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kExtensionsMenuDismissedEventId, kBrowserViewElementId,
          BrowserElements::From(browser())->GetContext(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { ++dismissed_count; }));

  // Clicking the menu's close button (`CloseBubble()`) emits
  // `kExtensionsMenuDismissedEventId` on `kBrowserViewElementId`.
  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  {
    views::test::WidgetDestroyedWaiter waiter(
        extensions_coordinator()->GetExtensionsMenuWidget());
    extensions_coordinator()->GetDelegateForTesting()->CloseBubble();
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(1, dismissed_count);

  // Removing the last extension from the main page auto-closes the empty menu
  // with `ClosedReason::kUnspecified` and does not emit dismissal.
  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  {
    views::test::WidgetDestroyedWaiter waiter(
        extensions_coordinator()->GetExtensionsMenuWidget());
    UninstallExtension(extension_a->id());
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_coordinator()->IsShowing());
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(1, dismissed_count);

  // Removing the last extension while on its site permissions page returns to
  // `OpenMainPage()`, auto-closes the empty menu with `kUnspecified`, and
  // does not emit dismissal.
  scoped_refptr<const extensions::Extension> extension_b =
      InstallExtensionWithHostPermissions("Extension B", {"<all_urls>"});
  ASSERT_TRUE(extension_b);
  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(extensions_coordinator()->IsShowing());
  extensions_coordinator()->GetDelegateForTesting()->OpenSitePermissionsPage(
      extension_b->id());
  {
    views::test::WidgetDestroyedWaiter waiter(
        extensions_coordinator()->GetExtensionsMenuWidget());
    UninstallExtension(extension_b->id());
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_coordinator()->IsShowing());
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(1, dismissed_count);
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarButtonBrowserTest,
                       CujDismissalSuppressedWhenHostBrowserWindowCloses) {
  InstallExtension("Extension");

  BrowserWindowInterface* second_browser = CreateBrowser(profile());
  ExtensionsToolbarDesktop* second_container =
      BrowserView::GetBrowserViewForBrowser(second_browser)
          ->toolbar()
          ->extensions_container_for_testing();
  ASSERT_TRUE(second_container);
  ExtensionsToolbarButton* second_button =
      second_container->GetExtensionsButton();
  ASSERT_TRUE(second_button);
  ExtensionsMenuCoordinator* second_coordinator =
      second_container->GetExtensionsMenuCoordinatorForTesting();
  ASSERT_TRUE(second_coordinator);

  int dismissed_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kExtensionsMenuDismissedEventId, kBrowserViewElementId,
          BrowserElements::From(second_browser)->GetContext(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { ++dismissed_count; }));

  ActivateMenuButton(second_button);
  ASSERT_TRUE(second_coordinator->IsShowing());

  CloseBrowserSynchronously(second_browser);
  EXPECT_EQ(0, dismissed_count);
}

class ExtensionsToolbarButtonLegacyBrowserTest
    : public ExtensionsToolbarBrowserTest {
 public:
  ExtensionsToolbarButtonLegacyBrowserTest()
      : ExtensionsToolbarBrowserTest(
            /*enabled_features=*/{},
            /*disabled_features=*/{
                extensions_features::kExtensionsMenuAccessControl,
                features::kWebUIExtensionsContainer}) {}
};

IN_PROC_BROWSER_TEST_F(
    ExtensionsToolbarButtonLegacyBrowserTest,
    CrossWindowClickDoesNotSetClosingViaToggleOnOtherWindow) {
  InstallExtension("Extension");

  BrowserWindowInterface* browser_b = CreateBrowser(profile());
  ExtensionsToolbarDesktop* container_b =
      BrowserView::GetBrowserViewForBrowser(browser_b)
          ->toolbar()
          ->extensions_container_for_testing();
  ASSERT_TRUE(container_b);
  ExtensionsToolbarButton* button_b = container_b->GetExtensionsButton();
  ASSERT_TRUE(button_b);

  int dismissed_a = 0;
  int dismissed_b = 0;
  auto sub_a = ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
      kExtensionsMenuDismissedEventId, kBrowserViewElementId,
      BrowserElements::From(browser())->GetContext(),
      base::BindLambdaForTesting([&](ui::TrackedElement*) { ++dismissed_a; }));
  auto sub_b = ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
      kExtensionsMenuDismissedEventId, kBrowserViewElementId,
      BrowserElements::From(browser_b)->GetContext(),
      base::BindLambdaForTesting([&](ui::TrackedElement*) { ++dismissed_b; }));

  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(ExtensionsMenuView::IsShowing());
  views::Widget* menu_a =
      ExtensionsMenuView::GetExtensionsMenuViewForTesting()->GetWidget();

  {
    views::test::WidgetDestroyedWaiter waiter(menu_a);
    ActivateMenuButton(button_b);
    waiter.Wait();
  }
  EXPECT_FALSE(ExtensionsMenuView::IsShowing());
  EXPECT_EQ(0, dismissed_a);
  EXPECT_EQ(0, dismissed_b);

  ActivateMenuButton(button_b);
  ASSERT_TRUE(ExtensionsMenuView::IsShowing());
  {
    views::test::WidgetDestroyedWaiter waiter(
        ExtensionsMenuView::GetExtensionsMenuViewForTesting()->GetWidget());
    ExtensionsMenuView::Hide();
    waiter.Wait();
  }
  EXPECT_EQ(0, dismissed_b);
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarButtonLegacyBrowserTest,
                       CujDismissalEmittedOnToggleAndEscInLegacyMenu) {
  InstallExtension("Extension");

  int dismissed_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kExtensionsMenuDismissedEventId, kBrowserViewElementId,
          BrowserElements::From(browser())->GetContext(),
          base::BindLambdaForTesting(
              [&](ui::TrackedElement*) { ++dismissed_count; }));

  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(ExtensionsMenuView::IsShowing());
  {
    views::test::WidgetDestroyedWaiter waiter(
        ExtensionsMenuView::GetExtensionsMenuViewForTesting()->GetWidget());
    ActivateMenuButton(extensions_button());
    LayoutContainerIfNecessary();
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(1, dismissed_count);

  ActivateMenuButton(extensions_button());
  LayoutContainerIfNecessary();
  ASSERT_TRUE(ExtensionsMenuView::IsShowing());
  {
    views::Widget* widget =
        ExtensionsMenuView::GetExtensionsMenuViewForTesting()->GetWidget();
    views::test::WidgetDestroyedWaiter waiter(widget);
    widget->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
    waiter.Wait();
  }
  EXPECT_FALSE(extensions_button()->GetExtensionsMenuShowing());
  EXPECT_EQ(2, dismissed_count);
}
