// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/constrained_window/native_web_contents_modal_dialog_manager_views.h"

#include <memory>

#include "base/check.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

#if defined(USE_AURA)
#include "content/public/browser/web_contents.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window.h"
#include "ui/wm/core/visibility_controller.h"
#include "ui/wm/core/window_animations.h"
#include "ui/wm/core/window_modality_controller.h"
#endif

using web_modal::SingleWebContentsDialogManagerDelegate;
using web_modal::WebContentsModalDialogHost;

namespace constrained_window {

NativeWebContentsModalDialogManagerViews::
    NativeWebContentsModalDialogManagerViews(
        gfx::NativeWindow dialog,
        SingleWebContentsDialogManagerDelegate* native_delegate)
    : native_delegate_(native_delegate), dialog_(dialog) {
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(dialog_);
  CHECK(widget);
  widget_observation_.Observe(widget);
  widget->set_movement_disabled(true);

#if defined(USE_AURA)
  // TODO(wittman): remove once the new visual style is complete
  widget->GetNativeWindow()->SetProperty(aura::client::kConstrainedWindowKey,
                                         true);

  wm::SetWindowVisibilityAnimationType(
      widget->GetNativeWindow(), wm::WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);

  gfx::NativeView parent = widget->GetNativeView()->parent();
  wm::SetChildWindowVisibilityChangesAnimated(parent);
  // No animations should get performed on the window since that will re-order
  // the window stack which will then cause many problems.
  if (parent->parent()) {
    parent->parent()->SetProperty(aura::client::kAnimationsDisabledKey, true);
  }

  wm::SetModalParent(widget->GetNativeWindow(),
                     native_delegate_->GetWebContents()->GetNativeView());
#endif
}

NativeWebContentsModalDialogManagerViews::
    ~NativeWebContentsModalDialogManagerViews() = default;

// SingleWebContentsDialogManager:

bool NativeWebContentsModalDialogManagerViews::IsActive() const {
  return widget_observation_.GetSource()->IsActive();
}

void NativeWebContentsModalDialogManagerViews::Show() {
  // The host destroying means the dialogs will be destroyed in short order.
  // Avoid showing dialogs at this point as the necessary native window
  // services may not be present.
  if (host_destroying_) {
    return;
  }

  WebContentsModalDialogHost* host = host_observation_.GetSource();
  CHECK(host);

  views::Widget* widget = widget_observation_.GetSource();
  base::WeakPtr<NativeWebContentsModalDialogManagerViews> weak_this =
      weak_factory_.GetWeakPtr();
  constrained_window::UpdateWebContentsModalDialogPosition(widget, host);
  if (!weak_this || !host_observation_.IsObserving()) {
    return;
  }

  const bool should_activate =
      host_observation_.GetSource()->ShouldActivateDialog();
  {
#if defined(USE_AURA)
    std::unique_ptr<wm::SuspendChildWindowVisibilityAnimations> suspend;
    if (widget_shown_) {
      suspend = std::make_unique<wm::SuspendChildWindowVisibilityAnimations>(
          widget->GetNativeWindow()->parent());
    }
    widget_shown_ = true;
#endif
    if (should_activate) {
      widget->Show();
    } else {
      widget->ShowInactive();
    }
  }
  if (!weak_this) {
    return;
  }

  if (should_activate) {
    Focus();
    if (!weak_this) {
      return;
    }
  }

#if !defined(USE_AURA)
  // Don't re-animate when switching tabs. Note this is done on Mac only after
  // the initial Show() call above, and then "sticks" for later calls.
  // TODO(tapted): Consolidate this codepath with Aura.
  widget->SetVisibilityAnimationTransition(views::Widget::ANIMATE_HIDE);
#endif
}

void NativeWebContentsModalDialogManagerViews::Hide() {
  views::Widget* widget = widget_observation_.GetSource();
#if defined(USE_AURA)
  auto suspend = std::make_unique<wm::SuspendChildWindowVisibilityAnimations>(
      widget->GetNativeWindow()->parent());
#endif
  widget->Hide();
}

void NativeWebContentsModalDialogManagerViews::Close() {
  widget_observation_.GetSource()->Close();
}

void NativeWebContentsModalDialogManagerViews::Focus() {
  views::Widget* widget = widget_observation_.GetSource();
  if (widget->widget_delegate() &&
      widget->widget_delegate()->GetInitiallyFocusedView()) {
    base::WeakPtr<NativeWebContentsModalDialogManagerViews> weak_this =
        weak_factory_.GetWeakPtr();
    widget->widget_delegate()->GetInitiallyFocusedView()->RequestFocus();
    if (!weak_this) {
      return;
    }
  }
#if defined(USE_AURA)
  // We don't necessarily have a RootWindow yet.
  if (widget->GetNativeView()->GetRootWindow()) {
    widget->GetNativeView()->Focus();
  }
#endif
}

void NativeWebContentsModalDialogManagerViews::Pulse() {}

// web_modal::ModalDialogHostObserver:

void NativeWebContentsModalDialogManagerViews::OnPositionRequiresUpdate() {
  WebContentsModalDialogHost* host = host_observation_.GetSource();
  CHECK(host);
  constrained_window::UpdateWebContentsModalDialogPosition(
      widget_observation_.GetSource(), host);
}

void NativeWebContentsModalDialogManagerViews::OnHostDestroying() {
  host_observation_.Reset();
  host_destroying_ = true;
}

// views::WidgetObserver:

void NativeWebContentsModalDialogManagerViews::OnWidgetClosing(
    views::Widget* widget) {
  WidgetClosing(widget);
}

void NativeWebContentsModalDialogManagerViews::OnWidgetDestroying(
    views::Widget* widget) {
  WidgetClosing(widget);
}

void NativeWebContentsModalDialogManagerViews::HostChanged(
    WebContentsModalDialogHost* new_host) {
  host_observation_.Reset();
  if (!new_host) {
    return;
  }

  host_destroying_ = false;
  host_observation_.Observe(new_host);

  base::WeakPtr<NativeWebContentsModalDialogManagerViews> weak_this =
      weak_factory_.GetWeakPtr();
  views::Widget::ReparentNativeView(
      widget_observation_.GetSource()->GetNativeView(),
      new_host->GetHostView());
  if (!weak_this || !host_observation_.IsObserving()) {
    return;
  }

  OnPositionRequiresUpdate();
}

gfx::NativeWindow NativeWebContentsModalDialogManagerViews::dialog() {
  return dialog_;
}

void NativeWebContentsModalDialogManagerViews::WidgetClosing(
    views::Widget* widget) {
#if defined(USE_AURA)
  gfx::NativeView view = widget->GetNativeView()->parent();
  // Allow the parent to animate again.
  if (view && view->parent()) {
    view->parent()->ClearProperty(aura::client::kAnimationsDisabledKey);
  }
#endif
  widget_observation_.Reset();

  // Will cause this object to be deleted.
  native_delegate_->WillClose(widget->GetNativeWindow());
}

}  // namespace constrained_window
