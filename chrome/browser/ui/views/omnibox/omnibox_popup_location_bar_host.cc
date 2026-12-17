// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_config.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"
#include "content/public/browser/web_contents.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/presentation_feedback.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "content/public/browser/render_widget_host_view.h"
#endif

OmniboxPopupLocationBarHost::OmniboxPopupLocationBarHost(
    LocationBarView& location_bar,
    OmniboxController& controller)
    : location_bar_view_(location_bar), controller_(controller) {
  content_ = location_bar_view_->AddChildView(
      std::make_unique<OmniboxFullPopupWebUIContent>(
          this, /*sizer=*/nullptr,
          OmniboxPopupContentConfig::ForFullInLocationBar(), &location_bar,
          &controller));
  content_->SetVisible(false);
  content_observation_.Observe(content_);
  location_bar_observation_.Observe(&location_bar);
}

OmniboxPopupLocationBarHost::~OmniboxPopupLocationBarHost() {
  content_observation_.Reset();
  location_bar_observation_.Reset();
  if (OmniboxFullPopupWebUIContent* content = content_) {
    content_ = nullptr;
    location_bar_view_->RemoveChildViewT(content);
  }
}

void OmniboxPopupLocationBarHost::Show() {
  if (!content_) {
    return;
  }
  const bool was_shown = IsShown();
  content_->SetVisible(true);
  if (!was_shown) {
    // Reloads a crashed page and reattaches the WebContents detached on hide.
    content_->ShowUI();
    // As `OmniboxPopupPresenterBase::ShowWidget()` does, report the content as
    // presented only once the compositor shows it, so that a pending context
    // menu (see `OmniboxFullPopupWebUIContent::ShowPendingContextMenuIfReady()`)
    // doesn't open before the first frame.
    views::Widget* widget = location_bar_view_->GetWidget();
    if (ui::Compositor* compositor =
            widget ? widget->GetCompositor() : nullptr) {
      compositor->RequestPresentationTimeForNextFrame(
          base::BindOnce(&OmniboxPopupLocationBarHost::OnContentPresented,
                         presentation_weak_factory_.GetWeakPtr()));
    } else {
      content_->OnPopupWidgetPresentedChanged(true);
    }
  }
  content_->UpdateAimButtonVisibility();
  UpdateLayout();
}

void OmniboxPopupLocationBarHost::OnContentPresented(
    const gfx::PresentationFeedback& feedback) {
  if (IsShown()) {
    content_->OnPopupWidgetPresentedChanged(true);
  }
}

void OmniboxPopupLocationBarHost::Hide() {
  presentation_weak_factory_.InvalidateWeakPtrs();
  if (!content_) {
    return;
  }
  // Always drop a pending context menu request and reset the presented state,
  // even when not shown, so neither can carry over to a later show.
  content_->CancelPendingContextMenuRequest();
  content_->OnPopupWidgetPresentedChanged(false);
  if (IsShown()) {
    ClearFocusFromContent();
    content_->SetVisible(false);
    content_->HideUI();
  }
}

void OmniboxPopupLocationBarHost::RequestFocus() {
  // Only a shown host has the page attached. While hidden, `content_` may have
  // detached its WebContents, and `GetWebContents()` would then create and
  // attach a new blank one, so use the wrapped WebContents.
  if (!IsShown()) {
    return;
  }
  content_->RequestFocus();
  // Focus the page as well: if `content_` already has views focus,
  // `RequestFocus()` does nothing.
  if (content::WebContents* web_contents = content_->GetWrappedWebContents()) {
    web_contents->Focus();
  }
}

bool OmniboxPopupLocationBarHost::IsShown() const {
  return content_ && content_->GetVisible();
}

views::Widget* OmniboxPopupLocationBarHost::GetBrowserWidget() {
  views::Widget* widget = location_bar_view_->GetWidget();
  return widget ? widget->GetTopLevelWidget() : nullptr;
}

bool OmniboxPopupLocationBarHost::IsBrowserOrPopupActive() {
  views::Widget* browser_widget = GetBrowserWidget();
  return browser_widget && browser_widget->IsActive();
}

OmniboxPopupWebUIBaseContent* OmniboxPopupLocationBarHost::GetWebUIContent() {
  return content_;
}

void OmniboxPopupLocationBarHost::SetPermissionPromptShowing(bool showing) {}

bool OmniboxPopupLocationBarHost::IsClosePrevented() const {
  return false;
}

bool OmniboxPopupLocationBarHost::CompletedFirstVisuallyNonEmptyPaint() {
  return content_ && content_->CompletedFirstVisuallyNonEmptyPaint();
}

void OmniboxPopupLocationBarHost::DeactivateAndKillFocus() {}

bool OmniboxPopupLocationBarHost::DeferReshowPopup() {
  return false;
}

bool OmniboxPopupLocationBarHost::ShouldReceiveFocus() const {
  return true;
}

std::unique_ptr<OmniboxPopupDeactivationBlocker>
OmniboxPopupLocationBarHost::CreateDeactivationBlocker() {
  return nullptr;
}

OmniboxController* OmniboxPopupLocationBarHost::GetOmniboxController() {
  return &controller_.get();
}

void OmniboxPopupLocationBarHost::OnViewBoundsChanged(
    views::View* observed_view) {
  UpdateLayout();
}

void OmniboxPopupLocationBarHost::OnViewBlurred(views::View* observed_view) {
  // Focus moving within the omnibox, e.g. to `LocationBarView` on
  // `FocusLocation()`, isn't a blur. Deactivating the window is, as for
  // `OmniboxViewViews`.
  if (observed_view != content_ || IsViewsFocusInOmnibox()) {
    return;
  }
  // Query the top-level widget via `IsBrowserOrPopupActive()`: in macOS
  // fullscreen, `LocationBarView` lives in a non-activatable overlay widget.
  const bool is_window_active = IsBrowserOrPopupActive();
#if BUILDFLAG(IS_LINUX)
  // Widget activation is still being updated here, so check once it settles,
  // e.g. after an owned bubble took activation from the browser window.
  if (!is_window_active) {
    BlurIfWindowInactiveSoon();
    return;
  }
#endif  // BUILDFLAG(IS_LINUX)
  OmniboxPopupViewFullWebUI::BlurOmnibox(*controller_, is_window_active,
                                         /*should_keep_popup_open=*/false,
                                         [] {});
  if (location_bar_view_->GetWidget() && !is_window_active) {
    // `FocusManager::StoreFocusedView()` stores `content_` after `Blur()`
    // returns. Replace it with `LocationBarView` (the Full WebUI focus proxy),
    // whose `OnFocus()` refocuses the omnibox on reactivation, and which
    // `RestoreFocusedView()` can focus even if `content_` was hidden.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &OmniboxPopupLocationBarHost::StoreLocationBarForReactivation,
            weak_factory_.GetWeakPtr()));
  }
}

#if BUILDFLAG(IS_LINUX)
void OmniboxPopupLocationBarHost::BlurIfWindowInactive() {
  deferred_blur_subscriptions_.clear();
  // Focus came back, e.g. the window was reactivated, or the omnibox was
  // blurred another way.
  if (IsViewsFocusInOmnibox() || !controller_->edit_model()->has_focus()) {
    return;
  }
  views::Widget* browser_widget = GetBrowserWidget();
  if (OmniboxPopupViewFullWebUI::ShouldDeferBlurForBrowserPaintAsActive(
          *controller_, browser_widget)) {
    deferred_blur_subscriptions_ =
        OmniboxPopupViewFullWebUI::RegisterDeferredBlurCallbacks(
            *browser_widget,
            base::BindRepeating(
                &OmniboxPopupLocationBarHost::BlurIfWindowInactiveSoon,
                weak_factory_.GetWeakPtr()));
    return;
  }
  // Closing the popup and hiding `content_` clear stored focus on them (see
  // `LocationBarView::OnPopupStateChanged()` and `ClearFocusFromContent()`),
  // so replace `content_` with `LocationBarView` only after blurring.
  const bool is_window_active = IsBrowserOrPopupActive();
  views::FocusManager* focus_manager = location_bar_view_->GetFocusManager();
  const bool store_location_bar =
      !is_window_active && focus_manager &&
      focus_manager->GetStoredFocusView() == content_;
  OmniboxPopupViewFullWebUI::BlurOmnibox(*controller_, is_window_active,
                                         /*should_keep_popup_open=*/false,
                                         [] {});
  if (store_location_bar) {
    focus_manager->SetStoredFocusView(&*location_bar_view_);
  }
}

void OmniboxPopupLocationBarHost::BlurIfWindowInactiveSoon() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&OmniboxPopupLocationBarHost::BlurIfWindowInactive,
                     weak_factory_.GetWeakPtr()));
}
#endif  // BUILDFLAG(IS_LINUX)

bool OmniboxPopupLocationBarHost::IsViewsFocusInOmnibox() const {
  views::FocusManager* focus_manager = location_bar_view_->GetFocusManager();
  if (!focus_manager) {
    return false;
  }
  views::View* focused = focus_manager->GetFocusedView();
  return focused && (focused == &*location_bar_view_ ||
                     (content_ && content_->Contains(focused)));
}

void OmniboxPopupLocationBarHost::StoreLocationBarForReactivation() {
  views::FocusManager* focus_manager = location_bar_view_->GetFocusManager();
  if (!IsBrowserOrPopupActive() && focus_manager &&
      focus_manager->GetStoredFocusView() == content_) {
    focus_manager->SetStoredFocusView(&*location_bar_view_);
#if BUILDFLAG(IS_MAC)
    // While inactive, take native first responder away from the WebView, so
    // reactivation doesn't focus the page (WebView::OnWebContentsFocused())
    // before LocationBarView's posted refocus runs.
    focus_manager->ClearNativeFocus();
#endif
  }
}

void OmniboxPopupLocationBarHost::ClearFocusFromContent() {
  views::FocusManager* focus_manager = location_bar_view_->GetFocusManager();
  if (!content_ || !focus_manager) {
    return;
  }
  const bool stored_in_content =
      content_->Contains(focus_manager->GetStoredFocusView());
  const bool focused_in_content =
      content_->Contains(focus_manager->GetFocusedView());
  if (stored_in_content) {
    focus_manager->SetStoredFocusView(nullptr);
  }
  if (focused_in_content) {
    focus_manager->ClearFocus();
    return;
  }
#if BUILDFLAG(IS_MAC)
  content::WebContents* web_contents = content_->GetWrappedWebContents();
  const bool native_focus_in_content =
      web_contents && web_contents->GetRenderWidgetHostView() &&
      web_contents->GetRenderWidgetHostView()->HasFocus();
  // Clear native focus if `content_` still holds Cocoa first responder, or as
  // a fallback if `content_` is still the stored focus view (for instance,
  // after `RenderWidgetHostViewMac::HasFocus()` flips to false on window
  // deactivation, or inside `Blur()` during `SetFocusedViewWithReason()` before
  // the target view's `Focus()`). Skip the fallback when `kFocusNativeView`
  // changed focus, since another WebView (e.g. a click in the tab contents)
  // already took Cocoa first responder. Clearing native focus before
  // `SetVisible(false)` prevents AppKit from walking the key-view loop onto
  // the tab's WebView when hiding the first responder.
  if (native_focus_in_content ||
      (stored_in_content &&
       focus_manager->focus_change_reason() !=
           views::FocusManager::FocusChangeReason::kFocusNativeView)) {
    focus_manager->ClearNativeFocus();
  }
#endif
}

void OmniboxPopupLocationBarHost::UpdateLayout() {
  const gfx::Rect bounds = location_bar_view_->GetLocalBounds();
  if (!content_ || bounds.width() == 0) {
    return;
  }
  // Keep `content_` above children that `LocationBarView` adds later.
  location_bar_view_->ReorderChildView(content_, -1);
  content_->SetBoundsRect(bounds);
}
