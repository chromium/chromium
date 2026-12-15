// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/focus/browser_focus_controller_views.h"

#include <vector>

#include "base/check_deref.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/focus/browser_focus_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/user_education/common/help_bubble/help_bubble_factory_registry.h"
#include "components/user_education/views/help_bubble_view.h"
#include "ui/base/base_window.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/accessible_pane_view.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace {

bool IsShownAndActivatable(const views::Widget* widget) {
  return widget && !widget->IsClosed() && widget->IsVisible() &&
         widget->CanActivate();
}

// Returns whether `dialog` is shown in a widget that can take focus. A bubble
// stays anchored to its view while it is hidden, e.g. while its tab is in the
// background.
bool IsShownAndActivatable(const views::DialogDelegate& dialog) {
  return IsShownAndActivatable(dialog.GetWidget());
}

bool IsAccessibilityFocusTarget(views::FocusManager& focus_manager,
                                views::View* view) {
  return view && focus_manager.ContainsView(view) &&
         view->GetEnabledInViewsSubtree() && view->IsDrawn() &&
         view->GetViewAccessibility().IsAccessibilityFocusable();
}

// Focuses `focusable` and activates `widget`. On macOS, calls `Activate()` if
// `RequestFocus()` did not (such as when Full Keyboard Access is off).
void FocusAndActivateView(views::Widget* widget, views::View* focusable) {
#if BUILDFLAG(IS_MAC)
  base::WeakPtr<views::Widget> weak_widget =
      widget ? widget->GetWeakPtr() : nullptr;
  focusable->RequestFocus();
  if (IsShownAndActivatable(weak_widget.get()) && !weak_widget->IsActive()) {
    weak_widget->Activate();
  }
#else
  views::FocusManager* const focus_manager = focusable->GetFocusManager();
  if (!focusable->IsFocusable() && focus_manager &&
      !focus_manager->keyboard_accessible() &&
      IsAccessibilityFocusTarget(*focus_manager, focusable)) {
    // `View::RequestFocus()` rejects `ACCESSIBLE_ONLY` views when
    // `keyboard_accessible()` is false, but `FocusManager` allows them.
    focus_manager->SetFocusedView(focusable);
  } else {
    focusable->RequestFocus();
  }
#endif
}

// Activates `widget` and focuses its initially focused view. Returns false if
// `widget` has no focus target (such as in a non-actionable loading state).
bool ActivateOptInPopupWidgetForAccessibility(views::Widget* widget) {
  views::FocusManager* const focus_manager = widget->GetFocusManager();
  if (!focus_manager) {
    return false;
  }

  if (widget->IsActive() && focus_manager->GetFocusedView()) {
    return true;
  }

  views::WidgetDelegate* const widget_delegate = widget->widget_delegate();
  views::View* const focusable =
      widget_delegate ? widget_delegate->GetInitiallyFocusedView() : nullptr;
  // Reject `FocusBehavior::NEVER` views (such as inert spinners). On macOS,
  // still activate the widget when Full Keyboard Access is off, matching
  // `BubbleDialogDelegate` below.
  if (!IsAccessibilityFocusTarget(*focus_manager, focusable)) {
    return false;
  }

  FocusAndActivateView(widget, focusable);
  return true;
}

}  // namespace

BrowserFocusControllerViews::BrowserFocusControllerViews(
    ui::BaseWindow* base_window,
    ui::UnownedUserDataHost& host,
    Profile* profile,
    BrowserElements* browser_elements,
    ToolbarButtonProvider* toolbar_button_provider)
    : BrowserFocusController(base_window, host),
      profile_(CHECK_DEREF(profile)),
      browser_elements_(CHECK_DEREF(browser_elements)),
      toolbar_button_provider_(CHECK_DEREF(toolbar_button_provider)) {}

BrowserFocusControllerViews::~BrowserFocusControllerViews() = default;

void BrowserFocusControllerViews::FocusWebContentsPane() {
  auto* multi_contents_view = views::AsViewClass<MultiContentsView>(
      GetViewForId(kMultiContentsViewElementId));
  if (multi_contents_view) {
    multi_contents_view->GetActiveContentsView()->RequestFocus();
  }
}

void BrowserFocusControllerViews::FocusInactivePopupForAccessibility() {
  if (ActivateFirstInactiveBubbleForAccessibility()) {
    return;
  }

  auto* infobar_container = views::AsViewClass<views::AccessiblePaneView>(
      GetViewForId(kInfoBarContainerElementId));
  if (infobar_container && !infobar_container->children().empty()) {
    infobar_container->SetPaneFocusAndFocusDefault();
  }
}

bool BrowserFocusControllerViews::
    ActivateFirstInactiveBubbleForAccessibility() {
  auto* const user_education =
      UserEducationServiceFactory::GetForBrowserContext(&*profile_);
  if (user_education &&
      user_education->help_bubble_factory_registry()
          .ToggleFocusForAccessibility(browser_elements_->GetContext())) {
    feature_engagement::TrackerFactory::GetForBrowserContext(&*profile_)
        ->NotifyEvent(
            feature_engagement::events::kFocusHelpBubbleAcceleratorPressed);
    return true;
  }

  // TODO: this fixes https://crbug.com/40668249 and https://crbug.com/40674460,
  // but a more general solution should be desirable to find any bubbles
  // anchored in the views hierarchy.
  views::DialogDelegate* bubble = nullptr;
  if (auto* control = toolbar_button_provider_->GetAppMenuControl()) {
    auto* dialog = control->GetDialogDelegate();
    if (dialog && !user_education::HelpBubbleView::IsHelpBubble(dialog) &&
        IsShownAndActivatable(*dialog)) {
      bubble = dialog;
    }
  }

  MultiContentsView* multi_contents_view = nullptr;
  if (!bubble) {
    if (auto* avatar =
            toolbar_button_provider_->GetAvatarToolbarButtonInterface()) {
      auto* dialog = avatar->GetDialogDelegate();
      if (dialog && !user_education::HelpBubbleView::IsHelpBubble(dialog) &&
          IsShownAndActivatable(*dialog)) {
        bubble = dialog;
      }
    }
    multi_contents_view = views::AsViewClass<MultiContentsView>(
        GetViewForId(kMultiContentsViewElementId));
    // Query the download bubble anchor through PinnedToolbarActions, which
    // covers the Views, WebUI and web app toolbars. The WebUI implementation
    // anchors the bubble to a TrackedElement rather than a View.
    // ToolbarButtonProvider::GetBubbleAnchor() isn't used here because the web
    // app frame toolbar ignores the action ID and returns the app menu anchor.
    views::BubbleAnchor download_anchor;
    if (auto* pinned_toolbar_actions =
            toolbar_button_provider_->GetPinnedToolbarActions()) {
      download_anchor =
          pinned_toolbar_actions->GetBubbleAnchor(kActionShowDownloads);
    }
    // The permission prompt and the page info bubble anchor to the permission
    // chips. The Views and the WebUI location bars register their chips under
    // the same identifiers, so this covers both.
    for (const views::BubbleAnchor& anchor : std::to_array<views::BubbleAnchor>(
             {views::BubbleAnchor(
                  browser_elements_->GetElement(kLocationBarElementId)),
              views::BubbleAnchor(browser_elements_->GetElement(
                  PermissionChipView::kPermissionRequestChipElementId)),
              views::BubbleAnchor(browser_elements_->GetElement(
                  PermissionChipView::kIndicatorChipElementId)),
              download_anchor,
              views::BubbleAnchor(GetViewForId(kTopContainerElementId)),
              views::BubbleAnchor(
                  multi_contents_view
                      ? multi_contents_view->GetActiveContentsContainerView()
                            ->GetToastAnchorView()
                      : nullptr)})) {
      if (auto* dialog = views::BubbleDialogDelegate::GetAnchoredDialog(anchor);
          dialog && !user_education::HelpBubbleView::IsHelpBubble(dialog) &&
          IsShownAndActivatable(*dialog)) {
        bubble = dialog;
        break;
      }
    }
  }

  // Fall back to any visible, activatable, focus-traversable bubble anchored to
  // a non-Views TrackedElement in this browser window (e.g. side panel toolbar
  // or permission chip anchors in per-document WebUI ElementContexts not
  // tracked by `browser_elements_`), or to a view in the contents area (e.g.
  // the FedCM bubble).
  if (!bubble) {
    if (views::Widget* const browser_widget =
            views::Widget::GetWidgetForNativeWindow(
                base_window().GetNativeWindow());
        browser_widget && browser_widget->GetNativeView()) {
      for (views::Widget* const child :
           views::Widget::GetAllOwnedWidgets(browser_widget->GetNativeView())) {
        if (child->IsClosed() || !child->IsVisible() || !child->CanActivate()) {
          continue;
        }
        views::BubbleDialogDelegate* const dialog =
            child->widget_delegate()
                ? child->widget_delegate()->AsBubbleDialogDelegate()
                : nullptr;
        if (!dialog || user_education::HelpBubbleView::IsHelpBubble(dialog)) {
          continue;
        }
        const views::BubbleAnchor anchor = dialog->GetAnchor();
        // Tabs share the views in the contents area, and a bubble stays
        // anchored to them while its tab is in the background. So
        // `GetAnchoredDialog()` may return the bubble of another tab, and the
        // visible bubble is matched by its widget instead.
        const views::View* const anchor_view = anchor.GetIfView();
        if ((anchor_view && multi_contents_view &&
             multi_contents_view->Contains(anchor_view)) ||
            (anchor.GetIfElement() &&
             views::BubbleDialogDelegate::GetAnchoredDialog(anchor) ==
                 dialog)) {
          bubble = dialog;
          break;
        }
      }
    }
  }

  if (bubble) {
    CHECK(!user_education::HelpBubbleView::IsHelpBubble(bubble));
    views::View* focusable = bubble->GetInitiallyFocusedView();

    if (!focusable) {
      focusable = bubble->GetCancelButton();
    }

    if (focusable) {
      FocusAndActivateView(bubble->GetWidget(), focusable);
      return true;
    }

    // Some bubbles have neither an initially focused view nor a cancel button,
    // e.g. the one-time permission prompt, whose buttons aren't dialog
    // buttons. Focus their first focusable view, like Tab from the anchor does.
    if (views::BubbleDialogDelegate* const bubble_delegate =
            bubble->AsBubbleDialogDelegate();
        bubble_delegate &&
        bubble_delegate->FocusFromAnchor(/*reverse=*/false)) {
      return true;
    }
  }

  // Try visible, activatable owned widgets with
  // `kFocusInactivePopupForAccessibilityKey`.
  views::Widget* const browser_widget =
      views::Widget::GetWidgetForNativeWindow(base_window().GetNativeWindow());
  if (!browser_widget || !browser_widget->GetNativeView()) {
    return false;
  }

  std::vector<base::WeakPtr<views::Widget>> opt_in_popup_widgets;
  for (views::Widget* const child :
       views::Widget::GetAllOwnedWidgets(browser_widget->GetNativeView())) {
    if (!IsShownAndActivatable(child) ||
        !child->GetProperty(kFocusInactivePopupForAccessibilityKey)) {
      continue;
    }
    // Earlier paths handle bubble dialogs (including help bubbles).
    if (child->widget_delegate() &&
        child->widget_delegate()->AsBubbleDialogDelegate()) {
      continue;
    }
    opt_in_popup_widgets.push_back(child->GetWeakPtr());
  }
  for (const base::WeakPtr<views::Widget>& popup_widget :
       opt_in_popup_widgets) {
    if (IsShownAndActivatable(popup_widget.get()) &&
        ActivateOptInPopupWidgetForAccessibility(popup_widget.get())) {
      return true;
    }
  }

  return false;
}

views::View* BrowserFocusControllerViews::GetViewForId(
    ui::ElementIdentifier element_id) {
  ui::TrackedElement* element = browser_elements_->GetElement(element_id);
  if (!element) {
    return nullptr;
  }

  views::TrackedElementViews* element_views =
      element->AsA<views::TrackedElementViews>();
  return element_views ? element_views->view() : nullptr;
}
