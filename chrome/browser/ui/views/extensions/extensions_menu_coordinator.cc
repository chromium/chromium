// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extensions_menu_coordinator.h"

#include <memory>

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extensions_menu_view_model.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/extensions/extensions_container_views.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_delegate_desktop.h"
#include "extensions/common/extension_features.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"

ExtensionsMenuCoordinator::ExtensionsMenuCoordinator(
    BrowserWindowInterface* browser,
    ExtensionsContainer* extensions_container)
    : browser_(browser),
      extensions_container_(CHECK_DEREF(extensions_container)) {}

ExtensionsMenuCoordinator::~ExtensionsMenuCoordinator() {
  dismissal_tracker_.Reset();
  if (views::View* const bubble_contents =
          bubble_view_observation_.GetSource()) {
    if (views::Widget* const menu = bubble_contents->GetWidget()) {
      // Close the menu widget synchronously as it may hold references back to
      // the coordinator and its host Browser.
      menu->CloseNow();
    }
  }
}

void ExtensionsMenuCoordinator::Show(
    views::BubbleAnchor anchor,
    ExtensionsContainerViews* extensions_container_views,
    base::RepeatingClosure on_back_button_clicked) {
  CHECK(base::FeatureList::IsEnabled(
            extensions_features::kExtensionsMenuAccessControl),
        base::NotFatalUntil::M162);
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate =
      CreateExtensionsMenuBubbleDialogDelegate(
          anchor, extensions_container_views,
          std::move(on_back_button_clicked));

  views::Widget* const widget =
      views::BubbleDialogDelegate::CreateBubbleDeprecated(
          std::move(bubble_delegate),
          views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET);
  dismissal_tracker_.Observe(widget);
  widget->Show();
}

void ExtensionsMenuCoordinator::Hide() {
  CHECK(base::FeatureList::IsEnabled(
            extensions_features::kExtensionsMenuAccessControl),
        base::NotFatalUntil::M162);
  if (views::Widget* const menu = GetExtensionsMenuWidget()) {
    // Close the widget asynchronously so any views or delegate frames currently
    // on the stack can unwind safely before teardown if Hide() is called
    // re-entrantly from a callback.
    menu->Close();
    // Immediately stop tracking the view so IsShowing() returns false.
    // `bubble_view_observation_` and `menu_delegate_` are reset when the widget
    // finishes closing in OnViewIsDeleting() (or if reopened before then).
    bubble_tracker_.SetView(nullptr);
  }
}

bool ExtensionsMenuCoordinator::IsShowing() const {
  return bubble_tracker_.view() != nullptr;
}

views::Widget* ExtensionsMenuCoordinator::GetExtensionsMenuWidget() {
  return IsShowing() ? bubble_tracker_.view()->GetWidget() : nullptr;
}

std::unique_ptr<views::BubbleDialogDelegate>
ExtensionsMenuCoordinator::CreateExtensionsMenuBubbleDialogDelegateForTesting(
    views::BubbleAnchor anchor,
    ExtensionsContainerViews* extensions_container_views) {
  return CreateExtensionsMenuBubbleDialogDelegate(anchor,
                                                  extensions_container_views);
}

std::unique_ptr<views::BubbleDialogDelegate>
ExtensionsMenuCoordinator::CreateExtensionsMenuBubbleDialogDelegate(
    views::BubbleAnchor anchor,
    ExtensionsContainerViews* extensions_container_views,
    base::RepeatingClosure on_back_button_clicked) {
  CHECK(base::FeatureList::IsEnabled(
            extensions_features::kExtensionsMenuAccessControl),
        base::NotFatalUntil::M162);
  if (views::View* const prev_bubble = bubble_view_observation_.GetSource()) {
    // If a previous bubble widget is still awaiting asynchronous teardown from
    // Hide(), finish closing it now so OnViewIsDeleting() cleans up its
    // observation and delegate in the proper view-destruction order before
    // observing the new bubble contents.
    if (views::Widget* const menu = prev_bubble->GetWidget()) {
      menu->CloseNow();
    } else {
      bubble_tracker_.SetView(nullptr);
      bubble_view_observation_.Reset();
      menu_delegate_.reset();
    }
  }

  views::BubbleBorder::Arrow arrow =
      extensions_container_views ? extensions_container_views->GetPopupArrow()
                                 : views::BubbleBorder::TOP_RIGHT;
  auto bubble_delegate = std::make_unique<views::BubbleDialogDelegate>(
      anchor, arrow, views::BubbleBorder::DIALOG_SHADOW, /*autosize=*/true);
  bubble_delegate->SetOwnedByWidget(
      views::WidgetDelegate::OwnedByWidgetPassKey());
  bubble_delegate->set_margins(gfx::Insets(0));
  bubble_delegate->set_fixed_width(
      views::LayoutProvider::Get()->GetDistanceMetric(
          ChromeDistanceMetric::DISTANCE_EXTENSIONS_MENU_WIDTH));
  if (anchor.GetIfView()) {
    // Let anchor view's MenuButtonController handle the highlight.
    bubble_delegate->set_highlight_button_when_shown(false);
  }
  bubble_delegate->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  bubble_delegate->SetEnableArrowKeyTraversal(true);

  auto* bubble_contents = bubble_delegate->SetContentsView(
      views::Builder<views::View>()
          .SetProperty(views::kElementIdentifierKey,
                       kExtensionsMenuBubbleElementId)
          .SetUseDefaultFillLayout(true)
          .Build());
  bubble_view_observation_.Observe(bubble_contents);
  bubble_tracker_.SetView(bubble_contents);

  menu_delegate_ = std::make_unique<ExtensionsMenuDelegateDesktop>(
      browser_, &extensions_container_.get(), extensions_container_views,
      bubble_contents, std::move(on_back_button_clicked));
  menu_delegate_->OpenMainPage();

  return bubble_delegate;
}

void ExtensionsMenuCoordinator::OnViewIsDeleting(views::View* observed_view) {
  bubble_tracker_.SetView(nullptr);
  bubble_view_observation_.Reset();
  // Reset the delegate to keep 1:1 lifetime with the view.
  menu_delegate_.reset();
}
