// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/focus/browser_focus_controller_views.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/focus/browser_focus_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

views::Widget* GetBrowserWidget(BrowserWindowInterface* browser_window) {
  return views::Widget::GetWidgetForNativeWindow(
      browser_window->GetWindow()->GetNativeWindow());
}

// Owns a client-owned inactive test bubble dialog and its widget so the widget
// is destroyed before the delegate.
struct TestAnchoredBubble {
  explicit TestAnchoredBubble(views::BubbleAnchor anchor,
                              std::unique_ptr<ui::DialogModel> dialog_model =
                                  ui::DialogModel::Builder()
                                      .DisableCloseOnDeactivate()
                                      .AddOkButton(base::DoNothing())
                                      .Build(),
                              bool can_activate = true)
      : host(std::make_unique<views::BubbleDialogModelHost>(
            std::move(dialog_model),
            anchor,
            views::BubbleBorder::Arrow::TOP_LEFT,
            /*autosize=*/true,
            /*owned_by_widget=*/false)) {
    host->SetCanActivate(can_activate);
    widget = views::BubbleDialogDelegate::CreateBubble(host.get());
    views::test::WidgetVisibleWaiter waiter(widget.get());
    widget->ShowInactive();
    waiter.Wait();
  }

  std::unique_ptr<views::BubbleDialogModelHost> host;
  std::unique_ptr<views::Widget> widget;
};

using BrowserFocusControllerViewsInteractiveTest = InProcessBrowserTest;

// Verifies that FocusInactivePopupForAccessibility() focuses an inactive bubble
// anchored to `kContextualTasksWebUIToolbarElementId` in a per-document WebUI
// `ElementContext` (such as a side panel quiet permission request bubble).
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_ContextualTasksToolbarAnchor) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const browser_widget = GetBrowserWidget(browser());
  ASSERT_TRUE(browser_widget);

  const ui::ElementContext document_context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ASSERT_NE(document_context, BrowserElements::From(browser())->GetContext());

  ui::test::TestElement toolbar_element(kContextualTasksWebUIToolbarElementId,
                                        document_context);
  toolbar_element.SetNativeView(browser_widget->GetNativeView());
  toolbar_element.SetScreenBounds(gfx::Rect(
      browser_widget->GetWindowBoundsInScreen().origin(), gfx::Size(100, 32)));
  toolbar_element.Show();

  TestAnchoredBubble bubble{views::BubbleAnchor(&toolbar_element)};
  ASSERT_EQ(bubble.host->GetAnchor().GetIfElement(), &toolbar_element);

  views::View* const initially_focused_view =
      bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(initially_focused_view);
  EXPECT_FALSE(bubble.widget->IsActive());
  EXPECT_FALSE(initially_focused_view->HasFocus());

  BrowserFocusController::From(browser())->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(bubble.widget.get(), true);
  EXPECT_TRUE(initially_focused_view->HasFocus());
}

// Verifies that FocusInactivePopupForAccessibility() also focuses an inactive
// bubble anchored to a per-document side panel permission chip element (outside
// `BrowserElements`).
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_PerDocumentPermissionChipAnchor) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const browser_widget = GetBrowserWidget(browser());
  ASSERT_TRUE(browser_widget);

  const ui::ElementContext document_context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ASSERT_NE(document_context, BrowserElements::From(browser())->GetContext());

  ui::test::TestElement chip_element(
      PermissionChipView::kPermissionRequestChipElementId, document_context);
  chip_element.SetNativeView(browser_widget->GetNativeView());
  chip_element.SetScreenBounds(gfx::Rect(
      browser_widget->GetWindowBoundsInScreen().origin(), gfx::Size(100, 32)));
  chip_element.Show();

  TestAnchoredBubble bubble{views::BubbleAnchor(&chip_element)};
  ASSERT_EQ(bubble.host->GetAnchor().GetIfElement(), &chip_element);

  views::View* const initially_focused_view =
      bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(initially_focused_view);
  EXPECT_FALSE(bubble.widget->IsActive());
  EXPECT_FALSE(initially_focused_view->HasFocus());

  BrowserFocusController::From(browser())->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(bubble.widget.get(), true);
  EXPECT_TRUE(initially_focused_view->HasFocus());
}

// Verifies that FocusInactivePopupForAccessibility() also focuses an inactive
// side panel bubble-only permission prompt whose default button is kNone and
// falls back to GetCancelButton().
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_ContextualTasksToolbarCancelOnlyBubble) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const browser_widget = GetBrowserWidget(browser());
  ASSERT_TRUE(browser_widget);

  const ui::ElementContext document_context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::test::TestElement toolbar_element(kContextualTasksWebUIToolbarElementId,
                                        document_context);
  toolbar_element.SetNativeView(browser_widget->GetNativeView());
  toolbar_element.SetScreenBounds(gfx::Rect(
      browser_widget->GetWindowBoundsInScreen().origin(), gfx::Size(100, 32)));
  toolbar_element.Show();

  TestAnchoredBubble bubble{
      views::BubbleAnchor(&toolbar_element),
      ui::DialogModel::Builder()
          .DisableCloseOnDeactivate()
          .AddOkButton(base::DoNothing())
          .AddCancelButton(base::DoNothing())
          .OverrideDefaultButton(ui::mojom::DialogButton::kNone)
          .Build()};
  ASSERT_FALSE(bubble.host->GetInitiallyFocusedView());

  views::View* const cancel_button = bubble.host->GetCancelButton();
  ASSERT_TRUE(cancel_button);
  EXPECT_FALSE(bubble.widget->IsActive());
  EXPECT_FALSE(cancel_button->HasFocus());

  BrowserFocusController::From(browser())->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(bubble.widget.get(), true);
  EXPECT_TRUE(cancel_button->HasFocus());
}

// Verifies that FocusInactivePopupForAccessibility() only activates side panel
// toolbar bubbles belonging to the target browser window and ignores bubbles
// anchored in another browser window's side panel toolbar.
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_ContextualTasksToolbarWindowIsolation) {
  BrowserWindowInterface* const foreground_browser =
      CreateBrowser(GetProfile());
  ASSERT_TRUE(foreground_browser);
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(foreground_browser));

  {
    views::Widget* const background_widget = GetBrowserWidget(browser());
    views::Widget* const foreground_widget =
        GetBrowserWidget(foreground_browser);
    ASSERT_TRUE(background_widget);
    ASSERT_TRUE(foreground_widget);
    ASSERT_NE(background_widget->GetPrimaryWindowWidget(),
              foreground_widget->GetPrimaryWindowWidget());

    // Operate on `foreground_browser` to avoid cross-window top-level
    // activation switches, which Wayland/Mutter's xdg_activation focus-stealing
    // prevention blocks.
    const ui::ElementContext background_context =
        ui::ElementContext::CreateFakeContextForTesting(1);
    const ui::ElementContext foreground_context =
        ui::ElementContext::CreateFakeContextForTesting(2);

    ui::test::TestElement background_toolbar_element(
        kContextualTasksWebUIToolbarElementId, background_context);
    background_toolbar_element.SetNativeView(
        background_widget->GetNativeView());
    background_toolbar_element.SetScreenBounds(
        gfx::Rect(background_widget->GetWindowBoundsInScreen().origin(),
                  gfx::Size(100, 32)));
    background_toolbar_element.Show();

    ui::test::TestElement foreground_toolbar_element(
        kContextualTasksWebUIToolbarElementId, foreground_context);
    foreground_toolbar_element.SetNativeView(
        foreground_widget->GetNativeView());
    foreground_toolbar_element.SetScreenBounds(
        gfx::Rect(foreground_widget->GetWindowBoundsInScreen().origin(),
                  gfx::Size(100, 32)));
    foreground_toolbar_element.Show();

    TestAnchoredBubble background_bubble{
        views::BubbleAnchor(&background_toolbar_element)};
    views::View* const background_focused_view =
        background_bubble.host->GetInitiallyFocusedView();
    ASSERT_TRUE(background_focused_view);
    EXPECT_FALSE(background_bubble.widget->IsActive());
    EXPECT_FALSE(background_focused_view->HasFocus());

    // When only `browser()` has a bubble open, `foreground_browser` must not
    // focus it.
    EXPECT_FALSE(BrowserFocusController::From(foreground_browser)
                     ->ActivateFirstInactiveBubbleForAccessibility());
    BrowserFocusController::From(foreground_browser)
        ->FocusInactivePopupForAccessibility();
    EXPECT_FALSE(background_bubble.widget->IsActive());
    EXPECT_FALSE(background_focused_view->HasFocus());

    // When both windows have bubbles open (even when `browser()` also has
    // another bubble anchored later), `foreground_browser` only considers
    // widgets owned by its own window and focuses its own bubble.
    TestAnchoredBubble foreground_bubble{
        views::BubbleAnchor(&foreground_toolbar_element)};
    views::View* const foreground_focused_view =
        foreground_bubble.host->GetInitiallyFocusedView();
    ASSERT_TRUE(foreground_focused_view);
    EXPECT_FALSE(foreground_bubble.widget->IsActive());
    EXPECT_FALSE(foreground_focused_view->HasFocus());

    TestAnchoredBubble newer_background_bubble{
        views::BubbleAnchor(&background_toolbar_element)};
    EXPECT_FALSE(newer_background_bubble.widget->IsActive());

    BrowserFocusController::From(foreground_browser)
        ->FocusInactivePopupForAccessibility();
    views::test::WaitForWidgetActive(foreground_bubble.widget.get(), true);
    EXPECT_TRUE(foreground_focused_view->HasFocus());
    EXPECT_FALSE(background_bubble.widget->IsActive());
    EXPECT_FALSE(background_focused_view->HasFocus());
    EXPECT_FALSE(newer_background_bubble.widget->IsActive());
  }

  CloseBrowserSynchronously(foreground_browser);
}

// Verifies that FocusInactivePopupForAccessibility() skips non-activatable
// bubbles anchored to non-Views TrackedElements and still focuses an
// activatable bubble owned by the same browser window.
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_SkipsNonActivatableBubble) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const browser_widget = GetBrowserWidget(browser());
  ASSERT_TRUE(browser_widget);

  const ui::ElementContext document_context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ASSERT_NE(document_context, BrowserElements::From(browser())->GetContext());

  ui::test::TestElement non_activatable_element(
      kContextualTasksWebUIToolbarElementId, document_context);
  non_activatable_element.SetNativeView(browser_widget->GetNativeView());
  non_activatable_element.SetScreenBounds(gfx::Rect(
      browser_widget->GetWindowBoundsInScreen().origin(), gfx::Size(100, 32)));
  non_activatable_element.Show();

  TestAnchoredBubble non_activatable_bubble{
      views::BubbleAnchor(&non_activatable_element),
      ui::DialogModel::Builder()
          .DisableCloseOnDeactivate()
          .AddOkButton(base::DoNothing())
          .Build(),
      /*can_activate=*/false};
  ASSERT_FALSE(non_activatable_bubble.widget->CanActivate());

  EXPECT_FALSE(BrowserFocusController::From(browser())
                   ->ActivateFirstInactiveBubbleForAccessibility());
  EXPECT_FALSE(non_activatable_bubble.widget->IsActive());

  ui::test::TestElement activatable_element(
      PermissionChipView::kPermissionRequestChipElementId, document_context);
  activatable_element.SetNativeView(browser_widget->GetNativeView());
  activatable_element.SetScreenBounds(gfx::Rect(
      browser_widget->GetWindowBoundsInScreen().origin(), gfx::Size(100, 32)));
  activatable_element.Show();

  TestAnchoredBubble activatable_bubble{
      views::BubbleAnchor(&activatable_element)};
  views::View* const initially_focused_view =
      activatable_bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(initially_focused_view);
  EXPECT_FALSE(activatable_bubble.widget->IsActive());

  BrowserFocusController::From(browser())->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(activatable_bubble.widget.get(), true);
  EXPECT_TRUE(initially_focused_view->HasFocus());
  EXPECT_FALSE(non_activatable_bubble.widget->IsActive());
}

// Verifies that `FocusInactivePopupForAccessibility()` skips hidden bubbles,
// e.g. ones of a background tab, and focuses a visible bubble anchored to the
// contents area, such as the FedCM bubble.
IN_PROC_BROWSER_TEST_F(BrowserFocusControllerViewsInteractiveTest,
                       FocusInactivePopupForAccessibility_SkipsHiddenBubbles) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  BrowserElementsViews* const browser_elements =
      BrowserElementsViews::From(browser());
  ASSERT_TRUE(browser_elements);

  // A bubble stays anchored to its view while it is hidden. The app menu dialog
  // is looked up first.
  ToolbarButtonProvider* const toolbar_button_provider =
      ToolbarButtonProvider::From(browser());
  ASSERT_TRUE(toolbar_button_provider);
  AppMenuControl* const app_menu = toolbar_button_provider->GetAppMenuControl();
  ASSERT_TRUE(app_menu);
  TestAnchoredBubble hidden_app_menu_bubble{app_menu->GetAnchor()};
  hidden_app_menu_bubble.widget->Hide();
  ASSERT_EQ(app_menu->GetDialogDelegate(), hidden_app_menu_bubble.host.get());

  // Tabs share the top container and the contents views.
  views::View* const top_container =
      browser_elements->GetView(kTopContainerElementId);
  ASSERT_TRUE(top_container);
  TestAnchoredBubble hidden_bubble{views::BubbleAnchor(top_container)};
  hidden_bubble.widget->Hide();
  ASSERT_FALSE(hidden_bubble.widget->IsVisible());

  views::View* const contents_web_view =
      browser_elements->GetView(ContentsWebView::kContentsWebViewElementId);
  ASSERT_TRUE(contents_web_view);
  TestAnchoredBubble contents_bubble{views::BubbleAnchor(contents_web_view)};
  views::View* const initially_focused_view =
      contents_bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(initially_focused_view);
  EXPECT_FALSE(contents_bubble.widget->IsActive());

  BrowserFocusController::From(browser())->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(contents_bubble.widget.get(), true);
  EXPECT_TRUE(initially_focused_view->HasFocus());
  EXPECT_FALSE(hidden_app_menu_bubble.widget->IsVisible());
  EXPECT_FALSE(hidden_bubble.widget->IsVisible());
}

}  // namespace
