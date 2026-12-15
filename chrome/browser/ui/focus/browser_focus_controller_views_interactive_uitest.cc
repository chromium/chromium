// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/focus/browser_focus_controller_views.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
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
#include "ui/views/widget/widget_delegate.h"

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

// Client-owned inactive popup widget that does not use BubbleDialogDelegate.
class TestInactivePopup : public views::WidgetDelegate {
 public:
  TestInactivePopup(views::Widget* parent_widget,
                    bool opt_in,
                    bool can_activate = true) {
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.parent = parent_widget->GetNativeView();
    params.delegate = this;
    params.activatable = can_activate
                             ? views::Widget::InitParams::Activatable::kYes
                             : views::Widget::InitParams::Activatable::kNo;
    params.bounds = gfx::Rect(parent_widget->GetWindowBoundsInScreen().origin(),
                              gfx::Size(200, 100));
    widget_.Init(std::move(params));
    auto* contents = widget_.SetContentsView(std::make_unique<views::View>());
    first_button_ =
        contents->AddChildView(std::make_unique<views::MdTextButton>(
            views::Button::PressedCallback(), u"First"));
    first_button_->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
    second_button_ =
        contents->AddChildView(std::make_unique<views::MdTextButton>(
            views::Button::PressedCallback(), u"Second"));
    second_button_->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
    initially_focused_view_ = first_button_;
    if (opt_in) {
      widget_.SetProperty(kFocusInactivePopupForAccessibilityKey, true);
    }
    views::test::WidgetVisibleWaiter waiter(&widget_);
    widget_.ShowInactive();
    waiter.Wait();
  }

  TestInactivePopup(const TestInactivePopup&) = delete;
  TestInactivePopup& operator=(const TestInactivePopup&) = delete;
  ~TestInactivePopup() override = default;

  // views::WidgetDelegate:
  views::View* GetInitiallyFocusedView() override {
    return initially_focused_view_;
  }

  void set_initially_focused_view(views::View* view) {
    initially_focused_view_ = view;
  }
  views::Widget* widget() { return &widget_; }
  views::MdTextButton* first_button() { return first_button_; }
  views::MdTextButton* second_button() { return second_button_; }

 private:
  views::Widget widget_;
  raw_ptr<views::MdTextButton> first_button_ = nullptr;
  raw_ptr<views::MdTextButton> second_button_ = nullptr;
  raw_ptr<views::View> initially_focused_view_ = nullptr;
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

// Verifies that `FocusInactivePopupForAccessibility()` activates opt-in popups,
// preserves focus when active, and skips popups without a focus target.
IN_PROC_BROWSER_TEST_F(BrowserFocusControllerViewsInteractiveTest,
                       FocusInactivePopupForAccessibility_OptInPopupWidget) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const browser_widget = GetBrowserWidget(browser());
  ASSERT_TRUE(browser_widget);

  auto* const focus_controller = BrowserFocusController::From(browser());
  TestInactivePopup popup(browser_widget, /*opt_in=*/false);
  EXPECT_FALSE(popup.widget()->IsActive());
  EXPECT_FALSE(popup.first_button()->HasFocus());

  // Ignores popups without the opt-in property.
  EXPECT_FALSE(focus_controller->ActivateFirstInactiveBubbleForAccessibility());
  EXPECT_FALSE(popup.widget()->IsActive());

  // Activates the popup when the opt-in property is set.
  popup.widget()->SetProperty(kFocusInactivePopupForAccessibilityKey, true);
  focus_controller->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(popup.widget(), true);
  EXPECT_TRUE(popup.first_button()->HasFocus());

  // Keeps the focused view when the popup is already active.
  popup.second_button()->RequestFocus();
  EXPECT_TRUE(popup.second_button()->HasFocus());
  EXPECT_TRUE(focus_controller->ActivateFirstInactiveBubbleForAccessibility());
  EXPECT_TRUE(popup.second_button()->HasFocus());

  // Skips the inactive popup when `GetInitiallyFocusedView()` returns nullptr.
  popup.set_initially_focused_view(nullptr);
  browser_widget->Activate();
  views::test::WaitForWidgetActive(popup.widget(), false);
  EXPECT_FALSE(focus_controller->ActivateFirstInactiveBubbleForAccessibility());
  EXPECT_FALSE(popup.widget()->IsActive());

  // Activates a popup with an `ACCESSIBLE_ONLY` initially focused view.
  popup.first_button()->SetFocusBehavior(
      views::View::FocusBehavior::ACCESSIBLE_ONLY);
  popup.set_initially_focused_view(popup.first_button());
  EXPECT_TRUE(focus_controller->ActivateFirstInactiveBubbleForAccessibility());
  views::test::WaitForWidgetActive(popup.widget(), true);
#if !BUILDFLAG(IS_MAC)
  EXPECT_TRUE(popup.first_button()->HasFocus());
#endif
}

// Verifies that `FocusInactivePopupForAccessibility()` skips bubble dialogs,
// hidden popups, and unfocusable popups, then activates a valid one.
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_OptInPopupSkipsNonFocusableWidgets) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const browser_widget = GetBrowserWidget(browser());
  ASSERT_TRUE(browser_widget);

  TestInactivePopup hidden_popup(browser_widget, /*opt_in=*/true);
  hidden_popup.widget()->Hide();
  ASSERT_FALSE(hidden_popup.widget()->IsVisible());

  TestInactivePopup non_activatable_popup(browser_widget, /*opt_in=*/true,
                                          /*can_activate=*/false);
  ASSERT_FALSE(non_activatable_popup.widget()->CanActivate());

  TestInactivePopup no_target_popup(browser_widget, /*opt_in=*/true);
  no_target_popup.set_initially_focused_view(nullptr);

  TestInactivePopup disabled_target_popup(browser_widget, /*opt_in=*/true);
  disabled_target_popup.first_button()->SetEnabled(false);

  TestInactivePopup hidden_target_popup(browser_widget, /*opt_in=*/true);
  hidden_target_popup.first_button()->SetVisible(false);

  TestInactivePopup unfocusable_target_popup(browser_widget, /*opt_in=*/true);
  unfocusable_target_popup.first_button()->SetFocusBehavior(
      views::View::FocusBehavior::NEVER);

  // The opt-in fallback ignores bubble dialogs even when they set the property.
  TestAnchoredBubble bubble_dialog{
      views::BubbleAnchor(browser_widget->GetRootView())};
  bubble_dialog.widget->SetProperty(kFocusInactivePopupForAccessibilityKey,
                                    true);

  auto* const focus_controller = BrowserFocusController::From(browser());
  EXPECT_FALSE(focus_controller->ActivateFirstInactiveBubbleForAccessibility());

  TestInactivePopup valid_popup(browser_widget, /*opt_in=*/true);
  EXPECT_FALSE(valid_popup.widget()->IsActive());

  focus_controller->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(valid_popup.widget(), true);
  EXPECT_TRUE(valid_popup.first_button()->HasFocus());
  EXPECT_FALSE(hidden_popup.widget()->IsVisible());
  EXPECT_FALSE(non_activatable_popup.widget()->IsActive());
  EXPECT_FALSE(no_target_popup.widget()->IsActive());
  EXPECT_FALSE(disabled_target_popup.widget()->IsActive());
  EXPECT_FALSE(hidden_target_popup.widget()->IsActive());
  EXPECT_FALSE(unfocusable_target_popup.widget()->IsActive());
  EXPECT_FALSE(bubble_dialog.widget->IsActive());
}

// Verifies that anchored `BubbleDialogDelegate` bubbles take precedence over
// opt-in popups, and the opt-in popup activates once none remain.
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_AnchoredBubbleTakesPrecedenceOverOptInPopup) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* const browser_widget = GetBrowserWidget(browser());
  ASSERT_TRUE(browser_widget);
  BrowserElementsViews* const browser_elements =
      BrowserElementsViews::From(browser());
  ASSERT_TRUE(browser_elements);

  auto* const focus_controller = BrowserFocusController::From(browser());
  TestInactivePopup opt_in_popup(browser_widget, /*opt_in=*/true);
  EXPECT_FALSE(opt_in_popup.widget()->IsActive());

  // A browser-anchored bubble takes precedence.
  views::View* const top_container =
      browser_elements->GetView(kTopContainerElementId);
  ASSERT_TRUE(top_container);
  TestAnchoredBubble top_container_bubble{views::BubbleAnchor(top_container)};
  views::View* const top_bubble_focus_view =
      top_container_bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(top_bubble_focus_view);
  EXPECT_FALSE(top_container_bubble.widget->IsActive());

  focus_controller->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(top_container_bubble.widget.get(), true);
  EXPECT_TRUE(top_bubble_focus_view->HasFocus());
  EXPECT_FALSE(opt_in_popup.widget()->IsActive());

  // An owned bubble from `GetAllOwnedWidgets()` also takes precedence.
  top_container_bubble.widget->Hide();
  browser_widget->Activate();
  views::test::WaitForWidgetActive(top_container_bubble.widget.get(), false);

  const ui::ElementContext document_context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::test::TestElement toolbar_element(kContextualTasksWebUIToolbarElementId,
                                        document_context);
  toolbar_element.SetNativeView(browser_widget->GetNativeView());
  toolbar_element.SetScreenBounds(gfx::Rect(
      browser_widget->GetWindowBoundsInScreen().origin(), gfx::Size(100, 32)));
  toolbar_element.Show();

  TestAnchoredBubble element_bubble{views::BubbleAnchor(&toolbar_element)};
  views::View* const element_bubble_focus_view =
      element_bubble.host->GetInitiallyFocusedView();
  ASSERT_TRUE(element_bubble_focus_view);
  EXPECT_FALSE(element_bubble.widget->IsActive());

  focus_controller->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(element_bubble.widget.get(), true);
  EXPECT_TRUE(element_bubble_focus_view->HasFocus());
  EXPECT_FALSE(opt_in_popup.widget()->IsActive());

  // With no visible anchored bubble, the opt-in popup activates.
  element_bubble.widget->Hide();
  browser_widget->Activate();
  views::test::WaitForWidgetActive(element_bubble.widget.get(), false);

  focus_controller->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(opt_in_popup.widget(), true);
  EXPECT_TRUE(opt_in_popup.first_button()->HasFocus());
}

// Verifies that a browser window only activates its own opt-in popups.
IN_PROC_BROWSER_TEST_F(
    BrowserFocusControllerViewsInteractiveTest,
    FocusInactivePopupForAccessibility_OptInPopupWindowIsolation) {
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

    auto* const foreground_focus =
        BrowserFocusController::From(foreground_browser);
    TestInactivePopup background_popup(background_widget, /*opt_in=*/true);
    EXPECT_FALSE(background_popup.widget()->IsActive());

    EXPECT_FALSE(
        foreground_focus->ActivateFirstInactiveBubbleForAccessibility());
    EXPECT_FALSE(background_popup.widget()->IsActive());

    TestInactivePopup foreground_popup(foreground_widget, /*opt_in=*/true);
    EXPECT_FALSE(foreground_popup.widget()->IsActive());

    foreground_focus->FocusInactivePopupForAccessibility();
    views::test::WaitForWidgetActive(foreground_popup.widget(), true);
    EXPECT_TRUE(foreground_popup.first_button()->HasFocus());
    EXPECT_FALSE(background_popup.widget()->IsActive());
  }

  CloseBrowserSynchronously(foreground_browser);
}

}  // namespace
