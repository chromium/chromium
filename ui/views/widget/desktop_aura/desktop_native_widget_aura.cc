// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"

#include <cstdlib>
#include <memory>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_auto_reset.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/client/cursor_client.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/drag_drop_delegate.h"
#include "ui/aura/client/focus_client.h"
#include "ui/aura/client/window_parenting_client.h"
#include "ui/aura/env.h"
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/aura/window_occlusion_tracker.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/class_property.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/hit_test.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/owned_window_anchor.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider_key.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/corewm/tooltip.h"
#include "ui/views/corewm/tooltip_controller.h"
#include "ui/views/drag_utils.h"
#include "ui/views/views_delegate.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/desktop_aura/desktop_capture_client.h"
#include "ui/views/widget/desktop_aura/desktop_event_client.h"
#include "ui/views/widget/desktop_aura/desktop_focus_rules.h"
#include "ui/views/widget/desktop_aura/desktop_native_cursor_manager.h"
#include "ui/views/widget/desktop_aura/desktop_screen_position_client.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_platform.h"
#include "ui/views/widget/focus_manager_event_handler.h"
#include "ui/views/widget/native_widget_aura.h"
#include "ui/views/widget/root_view.h"
#include "ui/views/widget/tooltip_manager_aura.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_aura_utils.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/widget/window_reorderer.h"
#include "ui/wm/core/compound_event_filter.h"
#include "ui/wm/core/cursor_manager.h"
#include "ui/wm/core/decoration_controller.h"
#include "ui/wm/core/decoration_controller_delegate.h"
#include "ui/wm/core/focus_controller.h"
#include "ui/wm/core/native_cursor_manager.h"
#include "ui/wm/core/shadow_types.h"
#include "ui/wm/core/visibility_controller.h"
#include "ui/wm/core/window_animations.h"
#include "ui/wm/core/window_modality_controller.h"
#include "ui/wm/core/window_util.h"
#include "ui/wm/public/activation_client.h"

#if BUILDFLAG(IS_WIN)
#include "ui/base/win/shell.h"
#include "ui/gfx/win/hwnd_util.h"
#include "ui/views/widget/desktop_aura/desktop_native_cursor_manager_win.h"
#include "ui/wm/core/window_properties.h"
#endif

DEFINE_EXPORTED_UI_CLASS_PROPERTY_TYPE(VIEWS_EXPORT,
                                       views::DesktopNativeWidgetAura*)

namespace views {

DEFINE_UI_CLASS_PROPERTY_KEY(DesktopNativeWidgetAura*,
                             kDesktopNativeWidgetAuraKey,
                             nullptr)

namespace {

// This class provides functionality to create a top level widget to host a
// child window.
class DesktopNativeWidgetTopLevelHandler : public aura::WindowObserver,
                                           public WidgetObserver {
 public:
  // This function creates a widget with the bounds passed in which eventually
  // becomes the parent of the child window passed in.
  static aura::Window* CreateParentWindow(aura::Window* child_window,
                                          aura::Window* context,
                                          const gfx::Rect& bounds,
                                          bool full_screen,
                                          bool is_menu,
                                          ui::ZOrderLevel root_z_order) {
    // This instance will get deleted when the widget is destroyed.
    DesktopNativeWidgetTopLevelHandler* top_level_handler =
        new DesktopNativeWidgetTopLevelHandler;

    child_window->SetBounds(gfx::Rect(bounds.size()));

    Widget::InitParams init_params(
        Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
        full_screen ? Widget::InitParams::TYPE_WINDOW
        : is_menu   ? Widget::InitParams::TYPE_MENU
                    : Widget::InitParams::TYPE_POPUP);

#if BUILDFLAG(IS_WIN)
    // For menus, on Windows versions that support drop shadow remove
    // the standard frame in order to keep just the shadow.
    if (init_params.type == Widget::InitParams::TYPE_MENU) {
      init_params.remove_standard_frame = true;
    }
#endif
    if (base::FeatureList::IsEnabled(
            ::features::kOmitNativeFrameOnShadowlessMenus) &&
        child_window->GetProperty(wm::kShadowElevationKey) ==
            wm::kShadowElevationNone) {
      init_params.shadow_type = Widget::InitParams::ShadowType::kNone;
    }
    // If the window should be transparent, then ensure the top level widget
    // is also not opaque.
    if (child_window->GetTransparent()) {
      init_params.opacity = Widget::InitParams::WindowOpacity::kTranslucent;
    }
    init_params.bounds = bounds;
    init_params.layer_type = ui::LAYER_NOT_DRAWN;
    init_params.activatable = full_screen
                                  ? Widget::InitParams::Activatable::kYes
                                  : Widget::InitParams::Activatable::kNo;
    init_params.z_order = root_z_order;
    // Also provide the context, which Ozone (in particular - Wayland) will use
    // to parent this newly created toplevel native widget to. Please refer to
    // https://crrev.com/c/2831291 for more details.
    init_params.context = context;

    auto* anchor = child_window->GetProperty(aura::client::kOwnedWindowAnchor);
    if (anchor) {
      init_params.init_properties_container.SetProperty(
          aura::client::kOwnedWindowAnchor, *anchor);
      child_window->ClearProperty(aura::client::kOwnedWindowAnchor);
    }
    // Forward animation suppression (e.g. from UnboundedSurfaceWindowAura,
    // whose popped-out DOM surface must appear on its first frame without a
    // window manager fade crossfading with the page).
    if (child_window->GetProperty(aura::client::kAnimationsDisabledKey)) {
      init_params.init_properties_container.SetProperty(
          aura::client::kAnimationsDisabledKey, true);
    }

    // This widget instance will get deleted when the window is
    // destroyed.
    top_level_handler->top_level_widget_ = new Widget();
    // Ensure that we always use the DesktopNativeWidgetAura instance as the
    // native widget here. If we enter this code path in tests then it is
    // possible that we may end up with a NativeWidgetAura instance as the
    // native widget which breaks this code path.
    init_params.native_widget =
        new DesktopNativeWidgetAura(top_level_handler->top_level_widget_);
    top_level_handler->top_level_widget_->Init(std::move(init_params));

    top_level_handler->top_level_widget_->SetFullscreen(full_screen);
    top_level_handler->top_level_widget_->Show();

    aura::Window* native_window =
        top_level_handler->top_level_widget_->GetNativeView();
    child_window->AddObserver(top_level_handler);
    // Observe `top_level_widget_` via `WidgetObserver` when enabled so pure
    // screen moves (which do not change `native_window`'s local bounds) also
    // realign `child_window_` back to (0, 0). Otherwise preserve the legacy
    // `native_window` `WindowObserver` path.
    if (base::FeatureList::IsEnabled(
            ::features::kChildWindowRealignedOnWidgetMove)) {
      top_level_handler->top_level_widget_observation_.Observe(
          top_level_handler->top_level_widget_);
    } else {
      top_level_handler->native_window_observation_.Observe(native_window);
    }
    top_level_handler->child_window_ = child_window;
    top_level_handler->child_origin_in_screen_ = bounds.origin();
    return native_window;
  }

  DesktopNativeWidgetTopLevelHandler(
      const DesktopNativeWidgetTopLevelHandler&) = delete;
  DesktopNativeWidgetTopLevelHandler& operator=(
      const DesktopNativeWidgetTopLevelHandler&) = delete;

  // aura::WindowObserver overrides
  void OnWindowDestroying(aura::Window* window) override {
    if (native_window_observation_.IsObservingSource(window)) {
      native_window_observation_.Reset();
      // If the widget is being destroyed by the OS then we should not try and
      // destroy it again.
      top_level_widget_ = nullptr;
      return;
    }
    window->RemoveObserver(this);

    if (top_level_widget_) {
      top_level_widget_observation_.Reset();
      native_window_observation_.Reset();
      // When we receive a notification that the child of the window created
      // above is being destroyed we go ahead and initiate the destruction of
      // the corresponding widget.
      top_level_widget_->Close();
      top_level_widget_ = nullptr;
    }
    delete this;
  }

  void OnWindowBoundsChanged(aura::Window* window,
                             const gfx::Rect& old_bounds,
                             const gfx::Rect& new_bounds,
                             ui::PropertyChangeReason reason) override {
    // The position of the window may have changed. Hence we use SetBounds in
    // place of SetSize. We need to pass the bounds in screen coordinates to
    // the Widget::SetBounds function.
    if (top_level_widget_ && window == child_window_) {
      // The widget is already where RealignChildWindow() puts the child.
      if (realigning_child_window_) {
        return;
      }
      child_origin_in_screen_ = window->GetBoundsInScreen().origin();
      top_level_widget_->SetBounds(window->GetBoundsInScreen());
    } else if (top_level_widget_ &&
               native_window_observation_.IsObservingSource(window)) {
      RealignChildWindow();
    }
  }

  void OnWindowPropertyChanged(aura::Window* window,
                               const void* key,
                               intptr_t old) override {
    // The anchor places the top level widget (see
    // DesktopWindowTreeHostPlatform::GetOwnedWindowAnchorAndRectInDIP()), so
    // forward updates of the child window's anchor to it.
    if (!top_level_widget_ || window != child_window_ ||
        key != aura::client::kOwnedWindowAnchor) {
      return;
    }
    if (const ui::OwnedWindowAnchor* anchor =
            window->GetProperty(aura::client::kOwnedWindowAnchor)) {
      top_level_widget_->GetNativeView()->SetProperty(
          aura::client::kOwnedWindowAnchor, *anchor);
    }
  }

  // WidgetObserver:
  void OnWidgetDestroying(Widget* widget) override {
    top_level_widget_observation_.Reset();
    // If the widget is being destroyed by the OS then we should not try and
    // destroy it again.
    top_level_widget_ = nullptr;
  }

  void OnWidgetBoundsChanged(Widget* widget,
                             const gfx::Rect& new_bounds) override {
    // Realign the child on both moves and resizes of the hosting widget.
    RealignChildWindow();
  }

 private:
  DesktopNativeWidgetTopLevelHandler() = default;

  ~DesktopNativeWidgetTopLevelHandler() override = default;

  // Moves `child_window_` back to the origin of `top_level_widget_`. Only the
  // origin is realigned: the widget's size is the child's size after a
  // DIP/pixel round trip, so copying it back would feed rounding error into
  // the child on fractional device scale factors. The widget's origin goes
  // through the same round trip and may land up to a rounding step away from
  // where the child was placed; that offset is kept. Pulling the child to the
  // rounded origin would move it away from the position its owner requested
  // (e.g. a <select> popup's renderer), which then requests it again, and the
  // two never settle.
  void RealignChildWindow() {
    if (!child_window_ || !top_level_widget_) {
      return;
    }
    gfx::Vector2d offset =
        child_origin_in_screen_ -
        top_level_widget_->GetWindowBoundsInScreen().origin();
    const float scale = display::Screen::Get()
                            ->GetDisplayNearestWindow(child_window_)
                            .device_scale_factor();
    const int max_rounding_error = base::ClampCeil(1.0f / scale);
    if (std::abs(offset.x()) > max_rounding_error ||
        std::abs(offset.y()) > max_rounding_error) {
      offset = gfx::Vector2d();
    }
    // Observers of the bounds change may destroy `child_window_`, which
    // deletes `this`.
    base::WeakPtr<DesktopNativeWidgetTopLevelHandler> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    base::WeakAutoReset realigning(
        weak_this,
        &DesktopNativeWidgetTopLevelHandler::realigning_child_window_, true);
    child_window_->SetBounds(gfx::Rect(gfx::PointAtOffsetFromOrigin(offset),
                                       child_window_->bounds().size()));
    if (weak_this) {
      child_origin_in_screen_ = child_window_->GetBoundsInScreen().origin();
    }
  }

  raw_ptr<Widget> top_level_widget_ = nullptr;
  raw_ptr<aura::Window> child_window_ = nullptr;
  // Where `child_window_` was last placed on screen.
  gfx::Point child_origin_in_screen_;
  bool realigning_child_window_ = false;
  base::ScopedObservation<Widget, WidgetObserver> top_level_widget_observation_{
      this};
  base::ScopedObservation<aura::Window, aura::WindowObserver>
      native_window_observation_{this};
  base::WeakPtrFactory<DesktopNativeWidgetTopLevelHandler> weak_ptr_factory_{
      this};
};

class DesktopNativeWidgetAuraWindowParentingClient
    : public aura::client::WindowParentingClient {
 public:
  explicit DesktopNativeWidgetAuraWindowParentingClient(
      aura::Window* root_window)
      : root_window_(root_window) {
    aura::client::SetWindowParentingClient(root_window_, this);
  }

  DesktopNativeWidgetAuraWindowParentingClient(
      const DesktopNativeWidgetAuraWindowParentingClient&) = delete;
  DesktopNativeWidgetAuraWindowParentingClient& operator=(
      const DesktopNativeWidgetAuraWindowParentingClient&) = delete;

  ~DesktopNativeWidgetAuraWindowParentingClient() override {
    aura::client::SetWindowParentingClient(root_window_, nullptr);
  }

  // Overridden from client::WindowParentingClient:
  aura::Window* GetDefaultParent(aura::Window* window,
                                 const gfx::Rect& bounds,
                                 const int64_t display_id) override {
    // TODO(crbug.com/40192931): Re-enable this logic once Fuchsia's windowing
    // APIs provide the required functionality.
#if !BUILDFLAG(IS_FUCHSIA)
    bool is_fullscreen = window->GetProperty(aura::client::kShowStateKey) ==
                         ui::mojom::WindowShowState::kFullscreen;
    bool is_menu = window->GetType() == aura::client::WINDOW_TYPE_MENU;

    if (is_fullscreen || is_menu) {
      ui::ZOrderLevel root_z_order = ui::ZOrderLevel::kNormal;
      internal::NativeWidgetPrivate* native_widget =
          DesktopNativeWidgetAura::ForWindow(root_window_);
      if (native_widget) {
        root_z_order = native_widget->GetZOrderLevel();
      }

      return DesktopNativeWidgetTopLevelHandler::CreateParentWindow(
          window, root_window_ /* context */, bounds, is_fullscreen, is_menu,
          root_z_order);
    }
#endif  // !BUILDFLAG(IS_FUCHSIA)
    return root_window_;
  }

 private:
  raw_ptr<aura::Window> root_window_;
};

}  // namespace

class RootWindowDestructionObserver : public aura::WindowObserver {
 public:
  explicit RootWindowDestructionObserver(DesktopNativeWidgetAura* parent)
      : parent_(parent) {}

  RootWindowDestructionObserver(const RootWindowDestructionObserver&) = delete;
  RootWindowDestructionObserver& operator=(
      const RootWindowDestructionObserver&) = delete;

  ~RootWindowDestructionObserver() override = default;

 private:
  // Overridden from aura::WindowObserver:
  void OnWindowDestroyed(aura::Window* window) override {
    parent_->RootWindowDestroyed();
    window->RemoveObserver(this);
    delete this;
  }

  raw_ptr<DesktopNativeWidgetAura> parent_;
};

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, public:

int DesktopNativeWidgetAura::cursor_reference_count_ = 0;
DesktopNativeCursorManager* DesktopNativeWidgetAura::native_cursor_manager_ =
    nullptr;
wm::CursorManager* DesktopNativeWidgetAura::cursor_manager_ = nullptr;

DesktopNativeWidgetAura::DesktopNativeWidgetAura(
    internal::NativeWidgetDelegate* delegate)
    : desktop_window_tree_host_(nullptr),

      content_window_(new aura::Window(this)),
      native_widget_delegate_(delegate->AsWidget()->GetWeakPtr()) {
  aura::client::SetFocusChangeObserver(content_window_, this);
  wm::SetActivationChangeObserver(content_window_, this);
}

DesktopNativeWidgetAura::~DesktopNativeWidgetAura() {
  if (ownership_ == Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET) {
    // `drop_helper_` and `window_reorderer_` hold a pointer to
    // `native_widget_delegate_`'s root view. Reset them before deleting
    // `native_widget_delegate_` to avoid holding a briefly dangling ptr.
    drop_helper_.reset();
    window_reorderer_.reset();
    owned_native_widget_delegate.reset();
  } else {
    CloseNow();
  }
}

// static
DesktopNativeWidgetAura* DesktopNativeWidgetAura::ForWindow(
    aura::Window* window) {
  return window->GetProperty(kDesktopNativeWidgetAuraKey);
}

void DesktopNativeWidgetAura::OnHostClosed() {
  // Don't invoke Widget::OnNativeWidgetDestroying(), its done by
  // DesktopWindowTreeHost.

  // The WindowModalityController is at the front of the event pretarget
  // handler list. We destroy it first to preserve order symantics.
  if (window_modality_controller_) {
    window_modality_controller_.reset();
  }

  // Make sure we don't have capture. Otherwise CaptureController and
  // WindowEventDispatcher are left referencing a deleted Window.
  {
    aura::Window* capture_window = capture_client_->GetCaptureWindow();
    if (capture_window && host_->window()->Contains(capture_window)) {
      capture_window->ReleaseCapture();
    }
  }

  // DesktopWindowTreeHost owns the ActivationController which
  // DecorationController references. Make sure we destroy DecorationController
  // early on.
  decoration_controller_.reset();
  tooltip_manager_.reset();
  if (tooltip_controller_.get()) {
    host_->window()->RemovePreTargetHandler(tooltip_controller_.get());
    wm::SetTooltipClient(host_->window(), nullptr);
    tooltip_controller_.reset();
  }

  window_parenting_client_.reset();  // Uses host_->dispatcher() at destruction.

  capture_client_.reset();  // Uses host_->dispatcher() at destruction.

  focus_manager_event_handler_.reset();

  // FocusController uses |content_window_|. Destroy it now so that we don't
  // have to worry about the possibility of FocusController attempting to use
  // |content_window_| after it's been destroyed but before all child windows
  // have been destroyed.
  host_->window()->RemovePreTargetHandler(focus_client_.get());
  aura::client::SetFocusClient(host_->window(), nullptr);
  wm::SetActivationClient(host_->window(), nullptr);
  focus_client_.reset();

  host_->window()->RemovePreTargetHandler(root_window_event_filter_.get());

  host_observation_.Reset();
  // |drag_drop_client_| holds a raw_ptr on |desktop_window_tree_host_|, so we
  // need to destroy it first.
  drag_drop_client_.reset();
  // WindowEventDispatcher owns |desktop_window_tree_host_|.
  desktop_window_tree_host_ = nullptr;
  // Delete host after resetting `desktop_window_tree_host_` and
  // `content_window_` to avoid accessing the stale instance during deletion.
  host_.reset();
  content_window_ = nullptr;

  // |OnNativeWidgetDestroyed| may delete |this| if the object does not own
  // itself.
  bool should_delete_this =
      (ownership_ == Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET) ||
      (ownership_ == Widget::InitParams::CLIENT_OWNS_WIDGET);
  if (native_widget_delegate_) {
    native_widget_delegate_->OnNativeWidgetDestroyed();
  }
  if (should_delete_this) {
    delete this;
  }
}

void DesktopNativeWidgetAura::OnDesktopWindowTreeHostDestroyed(
    aura::WindowTreeHost* host) {
  if (use_desktop_native_cursor_manager_) {
    // We explicitly do NOT clear the cursor client property. Since the cursor
    // manager is a singleton, it can outlive any window hierarchy, and it's
    // important that objects attached to this destroying window hierarchy have
    // an opportunity to deregister their observers from the cursor manager.
    // They may want to do this when they are notified that they're being
    // removed from the window hierarchy, which happens soon after this
    // function when DesktopWindowTreeHost* calls DestroyDispatcher().
    native_cursor_manager_->RemoveHost(host);
  }

  aura::client::SetScreenPositionClient(host->window(), nullptr);
  position_client_.reset();

  aura::client::SetEventClient(host->window(), nullptr);
  event_client_.reset();
}

base::WeakPtr<internal::NativeWidgetPrivate>
DesktopNativeWidgetAura::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void DesktopNativeWidgetAura::NotifyAccessibilityEvent(
    ax::mojom::Event event_type) {
  if (!GetWidget() || !GetWidget()->GetRootView()) {
    return;
  }
  GetWidget()->GetRootView()->NotifyAccessibilityEventDeprecated(event_type,
                                                                 true);
}

void DesktopNativeWidgetAura::HandleActivationChanged(bool active) {
  if (!native_widget_delegate_ ||
      !native_widget_delegate_->ShouldHandleNativeWidgetActivationChanged(
          active)) {
    return;
  }
  wm::ActivationClient* activation_client =
      wm::GetActivationClient(host_->window());
  if (!activation_client) {
    return;
  }

  // Update `should_activate_` with the new activation state of this widget
  // while handling this change. We do this to ensure that the activation client
  // sees the correct activation state for this widget when handling the
  // activation change event. This is needed since the activation client may
  // check whether this widget can receive activation when deciding which window
  // should receive activation next.
  base::WeakAutoReset resetter(weak_ptr_factory_.GetWeakPtr(),
                               &DesktopNativeWidgetAura::should_activate_,
                               std::make_optional(active));

  // A re-entrant observer may destroy or close the widget, e.g. `CloseNow()`
  // on a WIDGET_OWNS_NATIVE_WIDGET widget clears `host_` and `content_window_`
  // in `OnHostClosed()` without deleting `this`.
  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  auto is_alive = [&weak_this, this] {
    return weak_this && native_widget_delegate_ && content_window_ && host_;
  };
  aura::Window* active_window = activation_client->GetActiveWindow();
  if (active) {
    // Keep another window in the root (e.g. a browser-modal dialog) active.
    const bool other_window_active =
        active_window && !content_window_->Contains(active_window);
    // Restore activation to the child window (e.g. a bubble) that was active
    // when this widget lost activation.
    aura::Window* child_to_reactivate =
        window_to_reactivate_.windows().empty()
            ? nullptr
            : window_to_reactivate_.windows().front();
    window_to_reactivate_.RemoveAll();
    if (!other_window_active && child_to_reactivate &&
        host_->window()->Contains(child_to_reactivate) &&
        child_to_reactivate->IsVisible()) {
      activation_client->ActivateWindow(child_to_reactivate);
      if (!is_alive()) {
        return;
      }
    } else if (GetWidget()->HasFocusManager() && !other_window_active) {
      // This function can be called before the focus manager has had a
      // chance to set the focused view. In which case we should get the
      // last focused view.
      views::FocusManager* focus_manager = GetWidget()->GetFocusManager();
      View* view_for_activation = focus_manager->GetFocusedView()
                                      ? focus_manager->GetFocusedView()
                                      : focus_manager->GetStoredFocusView();
      if (!view_for_activation || !view_for_activation->GetWidget()) {
        view_for_activation = GetWidget()->GetRootView();
        activation_client->ActivateWindow(content_window_);
        if (is_alive() && wm::IsActiveWindow(content_window_)) {
          restore_focus_on_activate_ = false;
        }
      } else if (view_for_activation == focus_manager->GetStoredFocusView()) {
        // Update activation before restoring focus to prevent race condition.
        // RestoreFocusedView() will activate the widget if Widget::IsActive()
        // is false. Note that IsActive() checks ActivationClient for active
        // widget, if ActivationClient is updated after focus, we risk running
        // into an infinite loop.
        // In practice, infinite loop does not happen because the window tree
        // host avoids re-entrance to Activate() when the OS's window is active.
        // But this is still a risk when two DNWAs both try to activate itself.
        activation_client->ActivateWindow(
            view_for_activation->GetWidget()->GetNativeView());
        // When desktop native widget has modal transient child, we don't
        // restore focused view here, as the modal transient child window will
        // get activated and focused. Thus, we are not left with multiple
        // focuses. For aura child widgets, since their views are managed by
        // |focus_manager|, we then allow restoring focused view.
        if (is_alive() &&
            !wm::GetModalTransient(GetWidget()->GetNativeView())) {
          focus_manager->RestoreFocusedView();
          // Set to false if desktop native widget has activated activation
          // change, so that aura window activation change focus restore
          // operation can be ignored.
          if (is_alive()) {
            restore_focus_on_activate_ = false;
          }
        }
      }
      if (!is_alive()) {
        return;
      }
    }

    if (GetWidget()->HasFocusManager()) {
      // A modal transient child, e.g. a window-modal dialog shown before this
      // widget was first activated, takes activation instead of
      // `content_window_`, so focus wasn't restored above. As `content_window_`
      // isn't active, it won't lose activation either, which is what normally
      // schedules a restore (see `OnWindowActivated()`). Schedule one for when
      // `content_window_` is activated, e.g. when the modal closes, so that a
      // view focused while the widget is inactive (see
      // `FocusManager::SetFocusedViewWithReason()`) gets focus then.
      // The same applies when another window keeps activation above.
      if (!wm::IsActiveWindow(content_window_)) {
        restore_focus_on_activate_ = true;
      }

      // Refreshes the focus info to IMF in case that IMF cached the old info
      // about focused text input client when it was "inactive".
      GetInputMethod()->OnFocus();
      if (!is_alive()) {
        return;
      }
    }

    if (!wm::IsActiveWindow(content_window_)) {
      return;
    }

    // TODO(nektar): We need to harmonize the firing of accessibility
    // events between platforms.
    // https://crbug.com/897177
    NotifyAccessibilityEvent(ax::mojom::Event::kWindowActivated);
  } else {
    const bool was_content_window_active = wm::IsActiveWindow(content_window_);

    // If we're not active we need to deactivate the corresponding
    // aura::Window. This way if a child widget is active it gets correctly
    // deactivated (child widgets don't get native desktop activation changes,
    // only aura activation changes).
    window_to_reactivate_.RemoveAll();
    if (active_window && active_window != content_window_ &&
        host_->window()->Contains(active_window)) {
      window_to_reactivate_.Add(active_window);
    }
    if (active_window) {
      activation_client->DeactivateWindow(active_window);
      if (!is_alive()) {
        return;
      }
      GetInputMethod()->OnBlur();
      if (!is_alive()) {
        return;
      }
    }

    if (!was_content_window_active) {
      return;
    }

    // TODO(nektar): We need to harmonize the firing of accessibility
    // events between platforms.
    // https://crbug.com/897177
    NotifyAccessibilityEvent(ax::mojom::Event::kWindowDeactivated);
  }

  if (!is_alive()) {
    return;
  }

  // At this point the FocusController's state should have been appropriately
  // updated, propagate the NativeWidget activation notification.
  native_widget_delegate_->OnNativeWidgetActivationChanged(active);
}

bool DesktopNativeWidgetAura::IsHandlingHostDeactivation() const {
  return should_activate_.has_value() && !should_activate_.value();
}

void DesktopNativeWidgetAura::OnHostWillClose() {
  // The host is going to close, but our DnD client may use it, so we need to
  // detach the DnD client and destroy it to avoid uses after free.
  aura::client::SetDragDropClient(host_->window(), nullptr);
  drag_drop_client_.reset();
}

gfx::NativeWindow DesktopNativeWidgetAura::GetNativeWindow() const {
  return content_window_;
}

void DesktopNativeWidgetAura::UpdateWindowTransparency() {
  if (!desktop_window_tree_host_->ShouldUpdateWindowTransparency()) {
    return;
  }

  const bool transparent =
      desktop_window_tree_host_->ShouldWindowContentsBeTransparent();

  auto* window_tree_host = desktop_window_tree_host_->AsWindowTreeHost();
  window_tree_host->compositor()->SetBackgroundColor(
      transparent
          ? SK_ColorTRANSPARENT
          : GetWidget()->GetColorProvider()->GetColor(ui::kColorFrameActive));
  window_tree_host->window()->SetTransparent(transparent);

  content_window_->SetTransparent(transparent);
  // Regardless of transparency or not, this root content window will always
  // fill its bounds completely, so set this flag to true to avoid an
  // unecessary clear before update.
  content_window_->SetFillsBoundsCompletely(true);
}

Widget::Widgets DesktopNativeWidgetAura::GetOwnedDesktopWidgets() {
  Widget::Widgets widgets;
  // Adds any Widgets owned by this NativeWidget's tree host.
  DesktopWindowTreeHost::WindowTreeHosts owned_tree_hosts =
      desktop_window_tree_host_->GetOwnedWindowTreeHosts();
  for (aura::WindowTreeHost* owned_tree_host : owned_tree_hosts) {
    widgets.merge(
        NativeWidgetPrivate::GetAllOwnedWidgets(owned_tree_host->window()));
  }
  return widgets;
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, internal::NativeWidgetPrivate implementation:
void DesktopNativeWidgetAura::InitNativeWidget(Widget::InitParams params) {
  ownership_ = params.ownership;
  widget_type_ = params.type;
  name_ = params.name;

#if BUILDFLAG(IS_WIN)
  // Inherit the exclusion from screen capture property from the parent or
  // context aura::Window.
  aura::Window* const inheritance_source =
      params.parent ? params.parent : params.context;

  if (inheritance_source &&
      inheritance_source->GetProperty(wm::kExcludeFromScreenCaptureKey)) {
    params.init_properties_container.SetProperty(
        wm::kExcludeFromScreenCaptureKey, true);
  }
#endif

  if (ownership_ == Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET) {
    owned_native_widget_delegate =
        base::WrapUnique(native_widget_delegate_.get());
  }

  content_window_->AcquireAllPropertiesFrom(
      std::move(params.init_properties_container));

  NativeWidgetAura::RegisterNativeWidgetForWindow(this, content_window_);
  content_window_->SetType(GetAuraWindowTypeForWidgetType(params.type));
  content_window_->Init(params.layer_type);
  wm::SetShadowElevation(content_window_, wm::kShadowElevationNone);

  if (!desktop_window_tree_host_) {
    if (params.desktop_window_tree_host) {
      desktop_window_tree_host_ = params.desktop_window_tree_host;
    } else {
      desktop_window_tree_host_ =
          DesktopWindowTreeHost::Create(native_widget_delegate_.get(), this);
    }
    host_.reset(desktop_window_tree_host_->AsWindowTreeHost());
  }
  host_->window()->SetProperty(kDesktopNativeWidgetAuraKey, this);
  desktop_window_tree_host_->Init(params);

#if BUILDFLAG(IS_WIN)
  desktop_window_tree_host_->SetExcludeFromScreenCapture(
      content_window_->GetProperty(wm::kExcludeFromScreenCaptureKey));
#endif

  host_->window()->AddChild(content_window_);
  host_->window()->AddObserver(new RootWindowDestructionObserver(this));

  // The WindowsModalityController event filter should be at the head of the
  // pre target handlers list. This ensures that it handles input events first
  // when modal windows are at the top of the Zorder.
  if (widget_type_ == Widget::InitParams::TYPE_WINDOW) {
    window_modality_controller_ =
        std::make_unique<wm::WindowModalityController>(host_->window());
  }

  // |root_window_event_filter_| must be created before
  // OnWindowTreeHostCreated() is invoked.

  // CEF sets focus to the window the user clicks down on.
  // TODO(beng): see if we can't do this some other way. CEF seems a heavy-
  //             handed way of accomplishing focus.
  // No event filter for aura::Env. Create CompoundEventFilter per
  // WindowEventDispatcher.
  root_window_event_filter_ = std::make_unique<wm::CompoundEventFilter>();
  host_->window()->AddPreTargetHandler(root_window_event_filter_.get());

  use_desktop_native_cursor_manager_ =
      desktop_window_tree_host_->ShouldUseDesktopNativeCursorManager();
  if (use_desktop_native_cursor_manager_) {
    // The host's dispatcher must be added to |native_cursor_manager_| before
    // OnNativeWidgetCreated() is called.
    cursor_reference_count_++;
    if (!native_cursor_manager_) {
      native_cursor_manager_ =
          desktop_window_tree_host_->GetSingletonDesktopNativeCursorManager();
    }

    native_cursor_manager_->AddHost(host());

    if (!cursor_manager_) {
      cursor_manager_ = new wm::CursorManager(
          std::unique_ptr<wm::NativeCursorManager>(native_cursor_manager_));
      cursor_manager_->SetDisplay(
          display::Screen::Get()->GetDisplayNearestWindow(host_->window()));
      if (::features::IsSystemCursorSizeSupported() ||
          ::features::ShouldUseCursorEventHook()) {
        native_cursor_manager_->InitSystemCursorObservers(cursor_manager_);
      }
    }
    aura::client::SetCursorClient(host_->window(), cursor_manager_);
  }

  host_->window()->SetName(params.name);
  content_window_->SetName("DesktopNativeWidgetAura - content window");
  desktop_window_tree_host_->OnNativeWidgetCreated(params);

  UpdateWindowTransparency();

  capture_client_ = std::make_unique<DesktopCaptureClient>(host_->window());

  wm::FocusController* focus_controller =
      new wm::FocusController(new DesktopFocusRules(content_window_, this));
  focus_client_.reset(focus_controller);
  aura::client::SetFocusClient(host_->window(), focus_controller);
  wm::SetActivationClient(host_->window(), focus_controller);
  host_->window()->AddPreTargetHandler(focus_controller);

  position_client_ = desktop_window_tree_host_->CreateScreenPositionClient();

  const bool should_enable_drag_drop =
      !base::FeatureList::IsEnabled(
          views::features::kDisableDragDropForUnneededWidgets) ||
      ShouldEnableDragDrop(params);

  if (should_enable_drag_drop) {
    drag_drop_client_ = desktop_window_tree_host_->CreateDragDropClient();
    // Mus returns null from CreateDragDropClient().
    if (drag_drop_client_) {
      aura::client::SetDragDropClient(host_->window(), drag_drop_client_.get());
    }
  }

  wm::SetActivationDelegate(content_window_, this);

  OnHostResized(host());

  host_observation_.Observe(host_.get());

  window_parenting_client_ =
      std::make_unique<DesktopNativeWidgetAuraWindowParentingClient>(
          host_->window());
  if (should_enable_drag_drop) {
    drop_helper_ = std::make_unique<DropHelper>(GetWidget()->GetRootView());
    aura::client::SetDragDropDelegate(content_window_, this);
  }

  if (params.type != Widget::InitParams::TYPE_TOOLTIP) {
    tooltip_manager_ = std::make_unique<TooltipManagerAura>(this);
    tooltip_controller_ = std::make_unique<corewm::TooltipController>(
        desktop_window_tree_host_->CreateTooltip(),
        wm::GetActivationClient(host_->window()));
    wm::SetTooltipClient(host_->window(), tooltip_controller_.get());
    host_->window()->AddPreTargetHandler(tooltip_controller_.get());
  }

  if (params.opacity == Widget::InitParams::WindowOpacity::kTranslucent &&
      desktop_window_tree_host_->ShouldCreateVisibilityController()) {
    visibility_controller_ = std::make_unique<wm::VisibilityController>();
    aura::client::SetVisibilityClient(host_->window(),
                                      visibility_controller_.get());
    wm::SetChildWindowVisibilityChangesAnimated(host_->window());
  }

  if (params.type == Widget::InitParams::TYPE_WINDOW) {
    focus_manager_event_handler_ = std::make_unique<FocusManagerEventHandler>(
        GetWidget(), host_->window());
  }

  event_client_ = std::make_unique<DesktopEventClient>();
  aura::client::SetEventClient(host_->window(), event_client_.get());

  decoration_controller_ = std::make_unique<wm::DecorationController>(
      wm::GetActivationClient(host_->window()), nullptr);

  OnSizeConstraintsChanged();

  window_reorderer_ = std::make_unique<WindowReorderer>(
      content_window_, GetWidget()->GetRootView());
}

void DesktopNativeWidgetAura::OnWidgetInitDone() {
  desktop_window_tree_host_->OnWidgetInitDone();
}

void DesktopNativeWidgetAura::ReparentNativeViewImpl(
    gfx::NativeView new_parent) {
  desktop_window_tree_host_->SetParent(
      new_parent ? new_parent->GetHost()->GetAcceleratedWidget()
                 : gfx::kNullAcceleratedWidget);
}

std::unique_ptr<FrameView> DesktopNativeWidgetAura::CreateFrameView() {
  return desktop_window_tree_host_->CreateFrameView();
}

bool DesktopNativeWidgetAura::ShouldUseNativeFrame() const {
  return desktop_window_tree_host_->ShouldUseNativeFrame();
}

bool DesktopNativeWidgetAura::ShouldWindowContentsBeTransparent() const {
  return desktop_window_tree_host_->ShouldWindowContentsBeTransparent();
}

void DesktopNativeWidgetAura::FrameTypeChanged() {
  desktop_window_tree_host_->FrameTypeChanged();
  UpdateWindowTransparency();
}

Widget* DesktopNativeWidgetAura::GetWidget() {
  return native_widget_delegate_ ? native_widget_delegate_->AsWidget()
                                 : nullptr;
}

const Widget* DesktopNativeWidgetAura::GetWidget() const {
  return native_widget_delegate_ ? native_widget_delegate_->AsWidget()
                                 : nullptr;
}

gfx::NativeView DesktopNativeWidgetAura::GetNativeView() const {
  return content_window_;
}

Widget* DesktopNativeWidgetAura::GetTopLevelWidget() {
  return GetWidget();
}

const ui::Compositor* DesktopNativeWidgetAura::GetCompositor() const {
  return content_window_ && content_window_->GetHost()
             ? content_window_->GetHost()->compositor()
             : nullptr;
}

const ui::Layer* DesktopNativeWidgetAura::GetLayer() const {
  return content_window_ ? content_window_->layer() : nullptr;
}

void DesktopNativeWidgetAura::ReorderNativeViews() {
  if (!content_window_) {
    return;
  }

  // Reordering native views causes multiple changes to the window tree.
  // Instantiate a ScopedPause to recompute occlusion once at the end of this
  // scope rather than after each individual change.
  // https://crbug.com/829918
  aura::WindowOcclusionTracker::ScopedPause pause_occlusion;
  if (window_reorderer_) {
    window_reorderer_->ReorderChildWindows();
  }
}

void DesktopNativeWidgetAura::ViewRemoved(View* view) {
  if (drop_helper_) {
    drop_helper_->ResetTargetViewIfEquals(view);
  }
}

void DesktopNativeWidgetAura::ClientDestroyedWidget() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->ClientDestroyedWidget();
  }
}

void DesktopNativeWidgetAura::SetNativeWindowProperty(const char* name,
                                                      void* value) {
  if (content_window_) {
    content_window_->SetNativeWindowProperty(name, value);
  }
}

void* DesktopNativeWidgetAura::GetNativeWindowProperty(const char* name) const {
  return content_window_ ? content_window_->GetNativeWindowProperty(name)
                         : nullptr;
}

TooltipManager* DesktopNativeWidgetAura::GetTooltipManager() const {
  return tooltip_manager_.get();
}

void DesktopNativeWidgetAura::SetCapture() {
  if (!content_window_) {
    return;
  }

  content_window_->SetCapture();
}

void DesktopNativeWidgetAura::ReleaseCapture() {
  if (!content_window_) {
    return;
  }

  content_window_->ReleaseCapture();
}

bool DesktopNativeWidgetAura::HasCapture() const {
  return content_window_ && content_window_->HasCapture() &&
         desktop_window_tree_host_ && desktop_window_tree_host_->HasCapture();
}

ui::InputMethod* DesktopNativeWidgetAura::GetInputMethod() {
  return host() ? host()->GetInputMethod() : nullptr;
}

void DesktopNativeWidgetAura::CenterWindow(const gfx::Size& size) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->CenterWindow(size);
  }
}

void DesktopNativeWidgetAura::GetWindowPlacement(
    gfx::Rect* bounds,
    ui::mojom::WindowShowState* maximized) const {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->GetWindowPlacement(bounds, maximized);
  }
}

bool DesktopNativeWidgetAura::SetWindowTitle(const std::u16string& title) {
  if (!desktop_window_tree_host_) {
    return false;
  }
  return desktop_window_tree_host_->SetWindowTitle(title);
}

void DesktopNativeWidgetAura::SetWindowIcons(const gfx::ImageSkia& window_icon,
                                             const gfx::ImageSkia& app_icon) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetWindowIcons(window_icon, app_icon);
  }

  if (content_window_) {
    NativeWidgetAura::AssignIconToAuraWindow(content_window_, window_icon,
                                             app_icon);
  }
}

void DesktopNativeWidgetAura::InitModalType(ui::mojom::ModalType modal_type) {
  // 99% of the time, we should not be asked to create a
  // DesktopNativeWidgetAura that is modal. We only support window modal
  // dialogs on the same lines as non AURA.
  desktop_window_tree_host_->InitModalType(modal_type);
}

void DesktopNativeWidgetAura::SetBackgroundColor(SkColor background_color) {
  desktop_window_tree_host_->SetBackgroundColor(background_color);
}

gfx::Rect DesktopNativeWidgetAura::GetWindowBoundsInScreen() const {
  return desktop_window_tree_host_
             ? desktop_window_tree_host_->GetWindowBoundsInScreen()
             : gfx::Rect();
}

gfx::Rect DesktopNativeWidgetAura::GetClientAreaBoundsInScreen() const {
  return desktop_window_tree_host_
             ? desktop_window_tree_host_->GetClientAreaBoundsInScreen()
             : gfx::Rect();
}

gfx::Rect DesktopNativeWidgetAura::GetRestoredBounds() const {
  return desktop_window_tree_host_
             ? desktop_window_tree_host_->GetRestoredBounds()
             : gfx::Rect();
}

std::string DesktopNativeWidgetAura::GetWorkspace() const {
  return desktop_window_tree_host_ ? desktop_window_tree_host_->GetWorkspace()
                                   : std::string();
}

void DesktopNativeWidgetAura::SetBounds(const gfx::Rect& bounds) {
  if (!desktop_window_tree_host_) {
    return;
  }
  desktop_window_tree_host_->SetBoundsInDIP(bounds);
}

void DesktopNativeWidgetAura::SetBoundsConstrained(const gfx::Rect& bounds) {
  if (!content_window_) {
    return;
  }
  SetBounds(NativeWidgetPrivate::ConstrainBoundsToDisplayWorkArea(bounds));
}

void DesktopNativeWidgetAura::SetSize(const gfx::Size& size) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetSize(size);
  }
}

void DesktopNativeWidgetAura::StackAbove(gfx::NativeView native_view) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->StackAbove(native_view);
  }
}

void DesktopNativeWidgetAura::StackAtTop() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->StackAtTop();
  }
}

bool DesktopNativeWidgetAura::IsStackedAbove(gfx::NativeView native_view) {
  return desktop_window_tree_host_ &&
         desktop_window_tree_host_->IsStackedAbove(native_view);
}

void DesktopNativeWidgetAura::SetShape(
    std::unique_ptr<Widget::ShapeRects> shape) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetShape(std::move(shape));
  }
}

void DesktopNativeWidgetAura::Close() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->Close();
  }
}

void DesktopNativeWidgetAura::CloseNow() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->CloseNow();
  }
}

void DesktopNativeWidgetAura::Show(ui::mojom::WindowShowState show_state,
                                   const gfx::Rect& restore_bounds) {
  if (!desktop_window_tree_host_) {
    return;
  }

  desktop_window_tree_host_->Show(show_state, restore_bounds);
}

void DesktopNativeWidgetAura::Hide() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->AsWindowTreeHost()->Hide();
  }
  if (content_window_) {
    content_window_->Hide();
  }
}

bool DesktopNativeWidgetAura::IsVisible() const {
  // The objects checked here should be the same objects changed in
  // ShowWithWindowState and ShowMaximizedWithBounds. For example, MS Windows
  // platform code might show the desktop window tree host early, meaning we
  // aren't fully visible as we haven't shown the content window. Callers may
  // short-circuit a call to show this widget if they think its already visible.
  return content_window_ && content_window_->TargetVisibility() &&
         desktop_window_tree_host_ && desktop_window_tree_host_->IsVisible();
}

bool DesktopNativeWidgetAura::IsVisibleOnScreen() const {
  if (!IsVisible() || IsMinimized()) {
    return false;
  }

  if (!desktop_window_tree_host_) {
    return false;
  }

  // Determine if the window is hidden in some other way, such as on a different
  // desktop.
  // TODO(crbug.com/410938804): implement workspace handling on other platforms.
#if BUILDFLAG(IS_WIN)
  // If a window is cloaked, it is not visible on screen because e.g., it is
  // on an invisible virtual desktop.
  // https://devblogs.microsoft.com/oldnewthing/20200302-00/?p=103507
  aura::WindowTreeHost* host = desktop_window_tree_host_->AsWindowTreeHost();
  if (gfx::IsWindowCloaked(host->GetAcceleratedWidget())) {
    return false;
  }
#endif

  // All checks pass, the window is visible on screen.
  return true;
}

void DesktopNativeWidgetAura::Activate() {
  // An explicit activation request targets `content_window_`, not the child
  // window that was active when this widget lost activation.
  window_to_reactivate_.RemoveAll();
  if (desktop_window_tree_host_ && content_window_) {
    const bool was_tree_active = desktop_window_tree_host_->IsActive();
    auto weak_this = weak_ptr_factory_.GetWeakPtr();
    desktop_window_tree_host_->Activate();
    if (!weak_this || !desktop_window_tree_host_ || !content_window_) {
      return;
    }

    if (desktop_window_tree_host_->IsActive()) {
      // If the window tree host was already active, treat this as a request to
      // focus `content_window_`. If it just activated synchronously while
      // another window in the root held activation, `HandleActivationChanged()`
      // kept that window active, so move focus to `content_window_` now.
      if ((was_tree_active &&
           focus_client_->GetFocusedWindow() != content_window_) ||
          !content_window_->Contains(focus_client_->GetFocusedWindow())) {
        focus_client_->FocusWindow(content_window_);
      }
    } else if (wm::ActivationClient* activation_client =
                   wm::GetActivationClient(host_->window())) {
      // Host activation is asynchronous. Clear any active non-modal sibling now
      // (`BaseFocusRules` preserves modal transients) so
      // `HandleActivationChanged(true)` activates `content_window_` when host
      // activation arrives.
      aura::Window* active_window = activation_client->GetActiveWindow();
      if (active_window && !content_window_->Contains(active_window)) {
        activation_client->ActivateWindow(content_window_);
      }
    }
  }
}

void DesktopNativeWidgetAura::Deactivate() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->Deactivate();
  }
}

bool DesktopNativeWidgetAura::IsActive() const {
  return content_window_ && desktop_window_tree_host_ &&
         desktop_window_tree_host_->IsActive() &&
         wm::IsActiveWindow(content_window_);
}

void DesktopNativeWidgetAura::PaintAsActiveChanged() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->PaintAsActiveChanged();
  }
}

void DesktopNativeWidgetAura::SetZOrderLevel(ui::ZOrderLevel order) {
  if (content_window_) {
    desktop_window_tree_host_->SetZOrderLevel(order);
  }
}

ui::ZOrderLevel DesktopNativeWidgetAura::GetZOrderLevel() const {
  if (desktop_window_tree_host_) {
    return desktop_window_tree_host_->GetZOrderLevel();
  }
  return ui::ZOrderLevel::kNormal;
}

void DesktopNativeWidgetAura::SetVisibleOnAllWorkspaces(bool always_visible) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetVisibleOnAllWorkspaces(always_visible);
  }
}

bool DesktopNativeWidgetAura::IsVisibleOnAllWorkspaces() const {
  return desktop_window_tree_host_ &&
         desktop_window_tree_host_->IsVisibleOnAllWorkspaces();
}

void DesktopNativeWidgetAura::Maximize() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->Maximize();
  }
}

void DesktopNativeWidgetAura::Minimize() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->Minimize();
  }
  internal::RootView* root_view =
      static_cast<internal::RootView*>(GetWidget()->GetRootView());
  root_view->ResetEventHandlers();
}

bool DesktopNativeWidgetAura::IsMaximized() const {
  return desktop_window_tree_host_ && desktop_window_tree_host_->IsMaximized();
}

bool DesktopNativeWidgetAura::IsMinimized() const {
  return desktop_window_tree_host_ && desktop_window_tree_host_->IsMinimized();
}

void DesktopNativeWidgetAura::Restore() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->Restore();
  }
}

void DesktopNativeWidgetAura::ShowWindowControlsMenu(const gfx::Point& point) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->ShowWindowControlsMenu(point);
  }
}

void DesktopNativeWidgetAura::SetFullscreen(bool fullscreen,
                                            int64_t target_display_id) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetFullscreen(fullscreen, target_display_id);
  }
}

bool DesktopNativeWidgetAura::IsFullscreen() const {
  return content_window_ && desktop_window_tree_host_->IsFullscreen();
}

void DesktopNativeWidgetAura::SetCanAppearInExistingFullscreenSpaces(
    bool can_appear_in_existing_fullscreen_spaces) {}

void DesktopNativeWidgetAura::SetOpacity(float opacity) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetOpacity(opacity);
  }
}

void DesktopNativeWidgetAura::SetAspectRatio(const gfx::SizeF& aspect_ratio,
                                             const gfx::Size& excluded_margin) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetAspectRatio(aspect_ratio, excluded_margin);
  }
}

void DesktopNativeWidgetAura::FlashFrame(bool flash_frame) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->FlashFrame(flash_frame);
  }
}

void DesktopNativeWidgetAura::RunDragDropLoop(
    std::unique_ptr<ui::OSExchangeData> data,
    const gfx::Point& location,
    int operation,
    ui::mojom::DragEventSource source) {
  if (!content_window_) {
    return;
  }

  views::RunDragDropLoop(content_window_, std::move(data), location, operation,
                         source);
}

void DesktopNativeWidgetAura::CancelDragDropLoop(View* view) {
  if (!content_window_) {
    return;
  }

  views::CancelDragDropLoop(content_window_);
}

void DesktopNativeWidgetAura::SchedulePaintInRect(const gfx::Rect& rect) {
  if (content_window_) {
    content_window_->SchedulePaintInRect(rect);
  }
}

void DesktopNativeWidgetAura::ScheduleLayout() {
  // ScheduleDraw() triggers a callback to
  // WindowDelegate::UpdateVisualState().
  if (content_window_) {
    content_window_->ScheduleDraw();
  }
}

void DesktopNativeWidgetAura::SetCursor(const ui::Cursor& cursor) {
  cursor_ = cursor;
  // The drag-and-drop client owns the cursor during a drag session.
  aura::client::DragDropClient* drag_drop_client =
      aura::client::GetDragDropClient(host_->window());
  if (drag_drop_client && drag_drop_client->IsDragDropInProgress()) {
    return;
  }
  aura::client::CursorClient* cursor_client =
      aura::client::GetCursorClient(host_->window());
  if (cursor_client) {
    cursor_client->SetCursor(cursor);
  }
}

bool DesktopNativeWidgetAura::IsMouseEventsEnabled() const {
  // We explicitly check |host_| here because it can be null during the process
  // of widget shutdown (even if |content_window_| is not), and must be valid to
  // determine if mouse events are enabled.
  if (!content_window_ || !host_) {
    return false;
  }
  aura::client::CursorClient* cursor_client =
      aura::client::GetCursorClient(host_->window());
  return cursor_client ? cursor_client->IsMouseEventsEnabled() : true;
}

bool DesktopNativeWidgetAura::IsMouseButtonDown() const {
  return aura::Env::GetInstance()->IsMouseButtonDown();
}

void DesktopNativeWidgetAura::ClearNativeFocus() {
  desktop_window_tree_host_->ClearNativeFocus();

  if (ShouldActivate()) {
    aura::client::GetFocusClient(content_window_)
        ->ResetFocusWithinActiveWindow(content_window_);
  }
}

gfx::Rect DesktopNativeWidgetAura::GetWorkAreaBoundsInScreen() const {
  return desktop_window_tree_host_
             ? desktop_window_tree_host_->GetWorkAreaBoundsInScreen()
             : gfx::Rect();
}

bool DesktopNativeWidgetAura::IsMoveLoopSupported() const {
  return desktop_window_tree_host_
             ? desktop_window_tree_host_->IsMoveLoopSupported()
             : true;
}

void DesktopNativeWidgetAura::PrepareForMoveLoop(
    Widget::MoveLoopSource source) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->PrepareForMoveLoop(source);
  }
}

void DesktopNativeWidgetAura::SetBypassWindowManager(bool bypass) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetBypassWindowManager(bypass);
  }
}

Widget::MoveLoopResult DesktopNativeWidgetAura::RunMoveLoop(
    const gfx::Vector2d& drag_offset,
    Widget::MoveLoopSource source,
    Widget::MoveLoopEscapeBehavior escape_behavior) {
  if (!desktop_window_tree_host_) {
    return Widget::MoveLoopResult::kCanceled;
  }
  return desktop_window_tree_host_->RunMoveLoop(drag_offset, source,
                                                escape_behavior);
}

void DesktopNativeWidgetAura::EndMoveLoop() {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->EndMoveLoop();
  }
}

void DesktopNativeWidgetAura::SetVisibilityChangedAnimationsEnabled(
    bool value) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetVisibilityChangedAnimationsEnabled(value);
  }
}

void DesktopNativeWidgetAura::SetVisibilityAnimationDuration(
    const base::TimeDelta& duration) {
  wm::SetWindowVisibilityAnimationDuration(content_window_, duration);
}

void DesktopNativeWidgetAura::SetVisibilityAnimationTransition(
    Widget::VisibilityTransition transition) {
  wm::WindowVisibilityAnimationTransition wm_transition = wm::ANIMATE_NONE;
  switch (transition) {
    case Widget::ANIMATE_SHOW:
      wm_transition = wm::ANIMATE_SHOW;
      break;
    case Widget::ANIMATE_HIDE:
      wm_transition = wm::ANIMATE_HIDE;
      break;
    case Widget::ANIMATE_BOTH:
      wm_transition = wm::ANIMATE_BOTH;
      break;
    case Widget::ANIMATE_NONE:
      wm_transition = wm::ANIMATE_NONE;
      break;
  }
  wm::SetWindowVisibilityAnimationTransition(content_window_, wm_transition);
}

ui::GestureRecognizer* DesktopNativeWidgetAura::GetGestureRecognizer() {
  return aura::Env::GetInstance()->gesture_recognizer();
}

ui::GestureConsumer* DesktopNativeWidgetAura::GetGestureConsumer() {
  return content_window_;
}

void DesktopNativeWidgetAura::OnSizeConstraintsChanged() {
  if (!desktop_window_tree_host_) {
    return;
  }
  NativeWidgetAura::SetResizeBehaviorFromDelegate(
      GetWidget()->widget_delegate(), content_window_);
  desktop_window_tree_host_->SizeConstraintsChanged();
}

void DesktopNativeWidgetAura::OnNativeViewHierarchyWillChange() {}

void DesktopNativeWidgetAura::OnNativeViewHierarchyChanged() {}

bool DesktopNativeWidgetAura::SetAllowScreenshots(bool allow) {
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetAllowScreenshots(allow);
    return true;
  }
  return false;
}

bool DesktopNativeWidgetAura::AreScreenshotsAllowed() {
  return desktop_window_tree_host_
             ? desktop_window_tree_host_->AreScreenshotsAllowed()
             : true;
}

#if BUILDFLAG(IS_WIN)
void DesktopNativeWidgetAura::SetExcludeFromScreenCapture(bool exclude) {
  if (content_window_->GetProperty(wm::kExcludeFromScreenCaptureKey) ==
      exclude) {
    return;
  }

  content_window_->SetProperty(wm::kExcludeFromScreenCaptureKey, exclude);
  if (desktop_window_tree_host_) {
    desktop_window_tree_host_->SetExcludeFromScreenCapture(exclude);
  }
}
#endif

bool DesktopNativeWidgetAura::IsDesktopNativeWidget() const {
  return true;
}

std::string DesktopNativeWidgetAura::GetName() const {
  return name_;
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, aura::WindowDelegate implementation:

gfx::Size DesktopNativeWidgetAura::GetMinimumSize() const {
  return native_widget_delegate_ ? native_widget_delegate_->GetMinimumSize()
                                 : gfx::Size();
}

std::optional<gfx::Size> DesktopNativeWidgetAura::GetMaximumSize() const {
  const gfx::Size max_size = native_widget_delegate_
                                 ? native_widget_delegate_->GetMaximumSize()
                                 : gfx::Size();
  return !max_size.IsZero() ? std::make_optional<gfx::Size>(max_size)
                            : std::nullopt;
}

gfx::NativeCursor DesktopNativeWidgetAura::GetCursor(const gfx::Point& point) {
  return cursor_;
}

int DesktopNativeWidgetAura::GetNonClientComponent(
    const gfx::Point& point) const {
  return native_widget_delegate_
             ? native_widget_delegate_->GetNonClientComponent(point)
             : 0;
}

bool DesktopNativeWidgetAura::ShouldDescendIntoChildForEventHandling(
    aura::Window* child,
    const gfx::Point& location) {
  return native_widget_delegate_
             ? native_widget_delegate_->ShouldDescendIntoChildForEventHandling(
                   content_window_->layer(), child, child->layer(), location)
             : false;
}

bool DesktopNativeWidgetAura::CanFocus() {
  return true;
}

void DesktopNativeWidgetAura::OnCaptureLost() {
  if (native_widget_delegate_) {
    native_widget_delegate_->OnMouseCaptureLost();
  }
}

void DesktopNativeWidgetAura::OnPaint(const ui::PaintContext& context) {
  if (native_widget_delegate_) {
    desktop_window_tree_host_->UpdateWindowShapeIfNeeded(context);
    native_widget_delegate_->OnNativeWidgetPaint(context);
  }
}

void DesktopNativeWidgetAura::OnDeviceScaleFactorChanged(
    float old_device_scale_factor,
    float new_device_scale_factor) {
  if (Widget* widget = GetWidget()) {
    widget->DeviceScaleFactorChanged(old_device_scale_factor,
                                     new_device_scale_factor);
  }
}

void DesktopNativeWidgetAura::OnWindowDestroying(aura::Window* window) {
  // Cleanup happens in OnHostClosed().
}

void DesktopNativeWidgetAura::OnWindowDestroyed(aura::Window* window) {
  // Cleanup happens in OnHostClosed(). We own |content_window_| (indirectly by
  // way of |dispatcher_|) so there should be no need to do any processing
  // here.
}

void DesktopNativeWidgetAura::OnWindowTargetVisibilityChanged(bool visible) {}

bool DesktopNativeWidgetAura::HasHitTestMask() const {
  return native_widget_delegate_ ? native_widget_delegate_->HasHitTestMask()
                                 : false;
}

void DesktopNativeWidgetAura::GetHitTestMask(SkPath* mask) const {
  if (native_widget_delegate_) {
    native_widget_delegate_->GetHitTestMask(mask);
  }
}

void DesktopNativeWidgetAura::UpdateVisualState() {
  if (native_widget_delegate_) {
    native_widget_delegate_->LayoutRootViewIfNecessary();
  }
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, ui::EventHandler implementation:

void DesktopNativeWidgetAura::OnKeyEvent(ui::KeyEvent* event) {
  if (event->is_char()) {
    // If a ui::InputMethod object is attached to the root window, character
    // events are handled inside the object and are not passed to this function.
    // If such object is not attached, character events might be sent (e.g. on
    // Windows). In this case, we just skip these.
    return;
  }
  // Renderer may send a key event back to us if the key event wasn't handled,
  // and the window may be invisible by that time.
  if (!content_window_->IsVisible()) {
    return;
  }
  if (native_widget_delegate_) {
    native_widget_delegate_->OnKeyEvent(event);
  }
}

void DesktopNativeWidgetAura::OnMouseEvent(ui::MouseEvent* event) {
  CHECK(content_window_->IsVisible(), base::NotFatalUntil::M163);

#if BUILDFLAG(IS_WIN)
  if (event->type() == ui::EventType::kMouseMoved) {
    // Showing a tooltip causes Windows to generate a MOUSE_MOVED
    // event to the same location it was already at; when that happens,
    // we need to throw the event away rather than acting as if someone
    // moved the mouse and showing a new tooltip.
    if (event->location() == last_mouse_loc_) {
      return;
    }
    last_mouse_loc_ = event->location();
  }
#endif

  if (tooltip_manager_.get()) {
    tooltip_manager_->UpdateTooltip();
  }
  TooltipManagerAura::UpdateTooltipManagerForCapture(this);
  if (native_widget_delegate_) {
    native_widget_delegate_->OnMouseEvent(event);
  }
  // WARNING: we may have been deleted.
}

void DesktopNativeWidgetAura::OnScrollEvent(ui::ScrollEvent* event) {
  if (!native_widget_delegate_) {
    return;
  }

  native_widget_delegate_->OnScrollEvent(event);
}

void DesktopNativeWidgetAura::OnGestureEvent(ui::GestureEvent* event) {
  if (native_widget_delegate_) {
    native_widget_delegate_->OnGestureEvent(event);
  }
}

std::string_view DesktopNativeWidgetAura::GetLogContext() const {
  return "DesktopNativeWidgetAura";
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, wm::ActivationDelegate implementation:

bool DesktopNativeWidgetAura::ShouldActivate() const {
  return (!should_activate_.has_value() || should_activate_.value()) &&
         (native_widget_delegate_ && native_widget_delegate_->CanActivate());
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, wm::ActivationChangeObserver implementation:

void DesktopNativeWidgetAura::OnWindowActivated(
    wm::ActivationChangeObserver::ActivationReason reason,
    aura::Window* gained_active,
    aura::Window* lost_active) {
  CHECK(content_window_ == gained_active || content_window_ == lost_active,
        base::NotFatalUntil::M163);
  if (gained_active == content_window_ && restore_focus_on_activate_) {
    // For OS_LINUX, desktop native widget may not be activated when child
    // widgets gets aura activation changes. Only when desktop native widget is
    // active, we can rely on aura activation to restore focused view.
    if (GetWidget() && GetWidget()->IsActive()) {
      restore_focus_on_activate_ = false;
      GetWidget()->GetFocusManager()->RestoreFocusedView();
    }
  } else if (lost_active == content_window_ && !restore_focus_on_activate_ &&
             GetWidget() && GetWidget()->HasFocusManager()) {
    restore_focus_on_activate_ = true;
    // Pass in false so that ClearNativeFocus() isn't invoked.
    GetWidget()->GetFocusManager()->StoreFocusedView(false);
  }

  // This widget is considered active when both its window tree host and its
  // content window are active. When the window tree host gains and looses
  // activation, the window tree host calls into HandleActivationChanged() which
  // notifies delegates of the activation change.
  // However the widget's content window can still be deactivated and activated
  // while the window tree host remains active. For e.g. if a child widget is
  // spawned (e.g. a bubble) the child's content window is activated and the
  // root content window is deactivated. This is a valid state since the window
  // tree host should remain active while the child is active. The child bubble
  // can then be closed and activation returns to the root content window - all
  // without the window tree host's activation state changing.
  // As the activation state of the content window changes we must ensure that
  // we notify this widget's delegate. Do this here for cases where we are not
  // handling an activation change in HandleActivationChanged() since delegates
  // will be notified of the change there directly.
  const bool content_window_activated = content_window_ == gained_active;
  const bool tree_host_active = desktop_window_tree_host_->IsActive();
  // TODO(crbug.com/597780431): Update focus rules to avoid focusing the desktop
  // widget's content window if its window tree host is not active.
  if (native_widget_delegate_ && !should_activate_.has_value() &&
      (tree_host_active || !content_window_activated)) {
    native_widget_delegate_->OnNativeWidgetActivationChanged(
        content_window_activated);
  }
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, aura::client::FocusChangeObserver implementation:

void DesktopNativeWidgetAura::OnWindowFocused(aura::Window* gained_focus,
                                              aura::Window* lost_focus) {
  if (!native_widget_delegate_) {
    return;
  }

  if (content_window_ == gained_focus) {
    native_widget_delegate_->OnNativeFocus();
  } else if (content_window_ == lost_focus) {
    native_widget_delegate_->OnNativeBlur();
  }
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, aura::WindowDragDropDelegate implementation:

void DesktopNativeWidgetAura::OnDragEntered(const ui::DropTargetEvent& event) {
  // Can only be called if drag and drop is enabled for this widget.
  CHECK(drop_helper_);
  last_drop_operation_ = drop_helper_->OnDragOver(
      event.data(), event.location(), event.source_operations());
}

aura::client::DragUpdateInfo DesktopNativeWidgetAura::OnDragUpdated(
    const ui::DropTargetEvent& event) {
  // Can only be called if drag and drop is enabled for this widget.
  CHECK(drop_helper_);
  last_drop_operation_ = drop_helper_->OnDragOver(
      event.data(), event.location(), event.source_operations());

  return aura::client::DragUpdateInfo(
      last_drop_operation_,
      ui::DataTransferEndpoint(ui::EndpointType::kDefault));
}

void DesktopNativeWidgetAura::OnDragExited() {
  // Can only be called if drag and drop is enabled for this widget.
  CHECK(drop_helper_);
  drop_helper_->OnDragExit();
}

aura::client::DragDropDelegate::DropCallback
DesktopNativeWidgetAura::GetDropCallback(const ui::DropTargetEvent& event) {
  // Can only be called if drag and drop is enabled for this widget.
  CHECK(drop_helper_);
  auto drop_helper_cb = drop_helper_->GetDropCallback(
      event.data(), event.location(), last_drop_operation_);
  return base::BindOnce(&DesktopNativeWidgetAura::PerformDrop,
                        weak_ptr_factory_.GetWeakPtr(),
                        std::move(drop_helper_cb));
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, aura::WindowTreeHostObserver implementation:

void DesktopNativeWidgetAura::OnHostCloseRequested(aura::WindowTreeHost* host) {
  GetWidget()->Close();
}

void DesktopNativeWidgetAura::OnHostResized(aura::WindowTreeHost* host) {
  // Don't update the bounds of the child layers when animating closed. If we
  // did it would force a paint, which we don't want. We don't want the paint
  // as we can't assume any of the children are valid.
  if (desktop_window_tree_host_->IsAnimatingClosed()) {
    return;
  }

  if (!native_widget_delegate_) {
    return;
  }

  gfx::Rect new_bounds = gfx::Rect(host->window()->bounds().size());
  content_window_->SetBounds(new_bounds);
  native_widget_delegate_->OnNativeWidgetSizeChanged(new_bounds.size());
}

void DesktopNativeWidgetAura::OnHostWorkspaceChanged(
    aura::WindowTreeHost* host) {
  if (native_widget_delegate_) {
    native_widget_delegate_->OnNativeWidgetWorkspaceChanged();
  }
}

void DesktopNativeWidgetAura::OnHostMovedInPixels(aura::WindowTreeHost* host) {
  TRACE_EVENT0("views", "DesktopNativeWidgetAura::OnHostMovedInPixels");
  if (native_widget_delegate_) {
    native_widget_delegate_->OnNativeWidgetMove();
  }
}

////////////////////////////////////////////////////////////////////////////////
// DesktopNativeWidgetAura, private:

void DesktopNativeWidgetAura::RootWindowDestroyed() {
  cursor_reference_count_--;
  if (cursor_reference_count_ == 0) {
    // We are the last DesktopNativeWidgetAura instance, and we are responsible
    // for cleaning up |cursor_manager_|.
    delete cursor_manager_;
    native_cursor_manager_ = nullptr;
    cursor_manager_ = nullptr;
  }
}

void DesktopNativeWidgetAura::PerformDrop(
    views::DropHelper::DropCallback drop_cb,
    std::unique_ptr<ui::OSExchangeData> data,
    ui::mojom::DragOperation& output_drag_op,
    std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner) {
  if (ShouldActivate()) {
    Activate();
  }

  if (drop_cb) {
    std::move(drop_cb).Run(std::move(data), output_drag_op,
                           std::move(drag_image_layer_owner));
  }
}

}  // namespace views
