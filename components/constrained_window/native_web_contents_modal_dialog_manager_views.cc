// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/constrained_window/native_web_contents_modal_dialog_manager_views.h"

#include <memory>

#include "base/check.h"
#include "base/scoped_observation.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

#if defined(USE_AURA)
#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "content/public/browser/web_contents.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/wm/core/visibility_controller.h"
#include "ui/wm/core/window_animations.h"
#include "ui/wm/core/window_modality_controller.h"
#include "ui/wm/core/window_util.h"
#endif

using web_modal::SingleWebContentsDialogManagerDelegate;
using web_modal::WebContentsModalDialogHost;

namespace constrained_window {

namespace {

#if defined(USE_AURA)
// Returns true when a web-modal dialog is hosted as a top-level Aura window
// outside the host window's subtree (e.g. a sibling window in an Ash desk
// container on ChromeOS), rather than a child widget or a separate
// DesktopNativeWidgetAura.
bool IsTopLevelSiblingAuraWidget(const views::Widget* widget) {
  return widget->is_top_level() && !widget->GetIsDesktopWidget() &&
         widget->widget_delegate() &&
         widget->widget_delegate()->force_top_level_for_child_modal();
}
#endif

}  // namespace

#if defined(USE_AURA)
class NativeWebContentsModalDialogManagerViews::
    TransientParentVisibilityObserver final : public aura::WindowObserver {
 public:
  // `owner` must be non-null and outlive this observer.
  explicit TransientParentVisibilityObserver(
      NativeWebContentsModalDialogManagerViews* owner)
      : owner_(CHECK_DEREF(owner)) {}

  TransientParentVisibilityObserver(const TransientParentVisibilityObserver&) =
      delete;
  TransientParentVisibilityObserver& operator=(
      const TransientParentVisibilityObserver&) = delete;
  ~TransientParentVisibilityObserver() override = default;

  void Observe(aura::Window* window) {
    observation_.Reset();
    if (window) {
      observation_.Observe(window);
    }
  }

  void Reset() { observation_.Reset(); }

  const aura::Window* GetSource() const { return observation_.GetSource(); }

  bool IsObserving() const { return observation_.IsObserving(); }

  // aura::WindowObserver:
  void OnWindowVisibilityChanged(aura::Window* window, bool visible) override {
    if (!observation_.IsObservingSource(window)) {
      return;
    }
    owner_->OnTransientParentVisibilityChanged(visible);
  }

  void OnWindowDestroying(aura::Window* window) override {
    if (observation_.IsObservingSource(window)) {
      observation_.Reset();
    }
  }

 private:
  const raw_ref<NativeWebContentsModalDialogManagerViews> owner_;
  base::ScopedObservation<aura::Window, aura::WindowObserver> observation_{
      this};
};
#endif

NativeWebContentsModalDialogManagerViews::
    NativeWebContentsModalDialogManagerViews(
        gfx::NativeWindow dialog,
        SingleWebContentsDialogManagerDelegate* native_delegate)
    : native_delegate_(native_delegate), dialog_(dialog) {
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(dialog_);
  CHECK(widget);
  widget_observation_.Observe(widget);
  if (!widget->is_top_level() || SupportsGlobalScreenCoordinates()) {
    widget->set_movement_disabled(true);
  }

#if defined(USE_AURA)
  // TODO(wittman): remove once the new visual style is complete
  widget->GetNativeWindow()->SetProperty(aura::client::kConstrainedWindowKey,
                                         true);

  wm::SetWindowVisibilityAnimationType(
      widget->GetNativeWindow(), wm::WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);

  if (!IsTopLevelSiblingAuraWidget(widget)) {
    gfx::NativeView parent = widget->GetNativeView()->parent();
    wm::SetChildWindowVisibilityChangesAnimated(parent);
    // No animations should get performed on the window since that will re-order
    // the window stack which will then cause many problems.
    if (parent->parent()) {
      parent->parent()->SetProperty(aura::client::kAnimationsDisabledKey, true);
    }
  } else {
    transient_parent_observer_ =
        std::make_unique<TransientParentVisibilityObserver>(this);
    transient_parent_observer_->Observe(
        wm::GetTransientParent(widget->GetNativeWindow()));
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

#if defined(USE_AURA)
  if (IsTopLevelSiblingAuraWidget(widget)) {
    should_be_visible_ = true;
    if (transient_parent_observer_ &&
        transient_parent_observer_->IsObserving() &&
        !transient_parent_observer_->GetSource()->TargetVisibility()) {
      // Wait until the transient parent is visible again (e.g. unminimized)
      // rather than showing an orphaned sibling dialog.
      return;
    }
  }
#endif

  const bool should_activate =
      host_observation_.GetSource()->ShouldActivateDialog();
  if (should_activate) {
    widget->Show();
  } else {
    widget->ShowInactive();
  }
  if (!weak_this) {
    return;
  }

  // Don't re-animate when switching tabs. This is set only after the initial
  // Show() call above and then sticks for subsequent Show() calls.
  widget->SetVisibilityAnimationTransition(views::Widget::ANIMATE_HIDE);

  if (should_activate) {
    Focus();
  }
}

void NativeWebContentsModalDialogManagerViews::Hide() {
  views::Widget* widget = widget_observation_.GetSource();
#if defined(USE_AURA)
  should_be_visible_ = false;
  std::unique_ptr<wm::SuspendChildWindowVisibilityAnimations> suspend;
  if (!IsTopLevelSiblingAuraWidget(widget)) {
    suspend = std::make_unique<wm::SuspendChildWindowVisibilityAnimations>(
        widget->GetNativeWindow()->parent());
  }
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
#if defined(USE_AURA)
    if (transient_parent_observer_) {
      transient_parent_observer_->Reset();
    }
#endif
    return;
  }

  host_destroying_ = false;
  host_observation_.Observe(new_host);

  views::Widget* widget = widget_observation_.GetSource();
  base::WeakPtr<NativeWebContentsModalDialogManagerViews> weak_this =
      weak_factory_.GetWeakPtr();
  bool reparented_sibling = false;
#if defined(USE_AURA)
  if (IsTopLevelSiblingAuraWidget(widget)) {
    aura::Window* dialog_window = widget->GetNativeView();
    aura::Window* new_transient_parent = new_host->GetHostView();
    aura::Window* old_transient_parent = wm::GetTransientParent(dialog_window);
    if (old_transient_parent != new_transient_parent) {
      if (transient_parent_observer_) {
        transient_parent_observer_->Reset();
      }
      if (old_transient_parent) {
        wm::RemoveTransientChild(old_transient_parent, dialog_window);
        if (!weak_this || !host_observation_.IsObserving()) {
          return;
        }
      }
      // Keep `dialog_window` as a sibling top-level window in the new
      // host's container rather than reparenting it into
      // `new_transient_parent`'s subtree. Reparent before adding the
      // transient relationship so `TransientWindowManager` restacks the
      // dialog above its new parent.
      aura::Window* new_container =
          new_transient_parent ? new_transient_parent->parent() : nullptr;
      if (new_container && dialog_window->parent() != new_container) {
        views::Widget::ReparentNativeView(dialog_window, new_container);
        if (!weak_this || !host_observation_.IsObserving()) {
          return;
        }
      }
      if (new_transient_parent) {
        wm::AddTransientChild(new_transient_parent, dialog_window);
        if (!weak_this || !host_observation_.IsObserving()) {
          return;
        }
        if (transient_parent_observer_) {
          transient_parent_observer_->Observe(new_transient_parent);
        }
      }
    } else if (transient_parent_observer_ &&
               !transient_parent_observer_->IsObserving() &&
               new_transient_parent) {
      transient_parent_observer_->Observe(new_transient_parent);
    }
    if (should_be_visible_ && new_transient_parent) {
      if (new_transient_parent->TargetVisibility() &&
          !dialog_window->TargetVisibility()) {
        Show();
        if (!weak_this || !host_observation_.IsObserving()) {
          return;
        }
      } else if (!new_transient_parent->TargetVisibility() &&
                 dialog_window->TargetVisibility()) {
        widget->Hide();
        if (!weak_this || !host_observation_.IsObserving()) {
          return;
        }
      }
    }
    reparented_sibling = true;
  }
#endif
  if (!reparented_sibling) {
    views::Widget::ReparentNativeView(widget->GetNativeView(),
                                      new_host->GetHostView());
  }
  if (!weak_this || !host_observation_.IsObserving()) {
    return;
  }

  OnPositionRequiresUpdate();
}

gfx::NativeWindow NativeWebContentsModalDialogManagerViews::dialog() {
  return dialog_;
}

#if defined(USE_AURA)
void NativeWebContentsModalDialogManagerViews::
    OnTransientParentVisibilityChanged(bool visible) {
  if (!visible || !should_be_visible_ || host_destroying_ ||
      !host_observation_.IsObserving()) {
    return;
  }
  views::Widget* widget = widget_observation_.GetSource();
  if (!widget->GetNativeWindow()->TargetVisibility()) {
    Show();
  }
}
#endif

void NativeWebContentsModalDialogManagerViews::WidgetClosing(
    views::Widget* widget) {
#if defined(USE_AURA)
  const bool is_sibling_widget = transient_parent_observer_ != nullptr;
  transient_parent_observer_.reset();
  if (!is_sibling_widget) {
    gfx::NativeView view = widget->GetNativeView()->parent();
    // Allow the parent to animate again.
    if (view && view->parent()) {
      view->parent()->ClearProperty(aura::client::kAnimationsDisabledKey);
    }
  }
#endif
  widget_observation_.Reset();

  // Will cause this object to be deleted.
  native_delegate_->WillClose(widget->GetNativeWindow());
}

}  // namespace constrained_window
