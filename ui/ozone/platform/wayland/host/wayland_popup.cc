// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_popup.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/ui_base_types.h"
#include "ui/display/display.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/common/wayland_util.h"
#include "ui/ozone/platform/wayland/host/wayland_bubble.h"
#include "ui/ozone/platform/wayland/host/wayland_buffer_manager_host.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_output.h"
#include "ui/ozone/platform/wayland/host/wayland_output_manager.h"
#include "ui/ozone/platform/wayland/host/wayland_subsurface.h"
#include "ui/ozone/platform/wayland/host/wayland_window_manager.h"
#include "ui/ozone/platform/wayland/host/xdg_popup.h"
#include "ui/ozone/platform/wayland/host/xdg_surface.h"

namespace ui {

namespace {

// Returns true if `a` and `b` overlap or share part of an edge. Compositors
// such as Mutter dismiss a popup whose surface does neither with its parent's.
bool OverlapsOrIsAdjacent(const gfx::Rect& a, const gfx::Rect& b) {
  if (a.Intersects(b)) {
    return true;
  }
  const bool overlap_x = a.x() < b.right() && b.x() < a.right();
  const bool overlap_y = a.y() < b.bottom() && b.y() < a.bottom();
  return ((a.x() == b.right() || a.right() == b.x()) && overlap_y) ||
         ((a.y() == b.bottom() || a.bottom() == b.y()) && overlap_x);
}

}  // namespace

WaylandPopup::WaylandPopup(PlatformWindowDelegate* delegate,
                           WaylandConnection* connection,
                           WaylandWindow* parent)
    : WaylandWindow(delegate, connection) {
  set_parent_window(parent);
  // TODO(crbug.com/330384470): Whether the popup appear depends on whether
  // anchor point is outside of the parent xdg_surface. On Mutter the popup will
  // not show when outside.
  LOG_IF(WARNING, !parent->CanBeXdgPopupParent())
      << "Popup's parent is a bubble. Wayland shell popup is not guaranteed to "
         "show up.";
}

WaylandPopup::~WaylandPopup() {
  // Child popups must be unmapped before `xdg_popup_` is destroyed.
  HideChildPopups();
}

bool WaylandPopup::CreateShellPopup() {
  CHECK(parent_window() && !xdg_popup_, base::NotFatalUntil::M163);

  MaybeReparentMenu();

  // Use `xdg_parent_window` and do appropriate origin transformations when
  // sending requests through Wayland.
  // Use `parent_window()` in all other cases.
  // The xdg parent can be hidden even when `parent_window()` is a visible
  // bubble, since hiding a popup doesn't hide its child bubbles.
  auto* xdg_parent_window = GetXdgParentWindow();
  if (!xdg_parent_window || !xdg_parent_window->IsVisible()) {
    return false;
  }

  if (applied_state().window_scale !=
      parent_window()->applied_state().window_scale) {
    // If scale changed while this was hidden (when WaylandPopup hides, parent
    // window's child is reset), update buffer scale accordingly.
    auto weak_this = AsWeakPtr();
    UpdateWindowScale(true);
    if (!weak_this) {
      return false;
    }
  }

  // The popup's bounds must be relative to the parent window's geometry, rather
  // than the root surface origin. See https://crbug.com/1292486.
  auto bounds_dip =
      wl::TranslateWindowBoundsToParentDIP(this, xdg_parent_window) -
      xdg_parent_window->GetWindowGeometryOffsetInDIP();
  bounds_dip.Inset(delegate()->CalculateInsetsInDIP(GetPlatformWindowState()));

  // At this point, both `bounds` and `anchor_rect` parameters here are in
  // UI coordinates space (i.e ui_scale'd), as they have just been provided by
  // upper UI layers. Since they are going to be used to issue Wayland requests,
  // eg: xdg_positioner, they must be reverse-transformed to Wayland DIP
  // coordinates space.
  const float ui_scale = applied_state().ui_scale;
  XdgPopup::InitParams params{
      .bounds = gfx::ScaleToEnclosingRectIgnoringError(bounds_dip, ui_scale),
      .anchor = delegate()->GetOwnedWindowAnchorAndRectInDIP(),
  };
  if (params.anchor.has_value()) {
    params.anchor->anchor_rect =
        TranslateAnchorRect(params.anchor->anchor_rect);
  }

  // Certain Wayland compositors (E.g. Mutter) expects wl_surface to have no
  // buffer attached when xdg-surface role is created.
  wl_surface_attach(root_surface()->surface(), nullptr, 0, 0);
  root_surface()->Commit(false);

  if (auto xdg_surface = std::make_unique<XdgSurface>(this, connection())) {
    if (xdg_surface->Initialize()) {
      auto xdg_popup = std::make_unique<XdgPopup>(std::move(xdg_surface));
      if (xdg_popup && xdg_popup->Initialize(params)) {
        xdg_popup_ = std::move(xdg_popup);
      }
    }
  }
  if (!xdg_popup_) {
    LOG(ERROR) << "Failed to create XdgPopup";
    return false;
  }

  parent_window()->set_child_popup(this);
  return true;
}

void WaylandPopup::MaybeReparentMenu() {
  // A menu can be requested as a child of a menu while it is placed over a
  // descendant of that menu instead, e.g. a context menu opened from an empty
  // nested submenu (crbug.com/414635394). If it neither overlaps nor touches
  // its requested parent, use the deepest open descendant menu that it does
  // overlap or touch as the parent.
  if (type() != PlatformWindowType::kMenu) {
    return;
  }
  WaylandWindow* const parent = GetXdgParentWindow();
  const gfx::Rect bounds = GetBoundsInDIP();
  if (!parent || OverlapsOrIsAdjacent(bounds, parent->GetBoundsInDIP())) {
    return;
  }
  WaylandWindow* new_parent = nullptr;
  for (WaylandWindow* current = parent; current;) {
    WaylandWindow* child = nullptr;
    for (WaylandWindow* window :
         connection()->window_manager()->GetAllWindows()) {
      if (window != this && window->AsWaylandPopup() &&
          window->type() == PlatformWindowType::kMenu && window->IsVisible() &&
          window->GetXdgParentWindow() == current) {
        child = window;
        break;
      }
    }
    if (child && OverlapsOrIsAdjacent(bounds, child->GetBoundsInDIP())) {
      new_parent = child;
    }
    current = child;
  }
  if (!new_parent) {
    return;
  }
  requested_parent_ = parent_window()->AsWeakPtr();
  set_parent_window(new_parent);
}

void WaylandPopup::Show(bool inactive) {
  if (xdg_popup_) {
    return;
  }

  // Dismiss the popup instead of letting it cover a security surface.
  if (ObscuresSecuritySurface(GetBoundsInDIP())) {
    OnCloseRequest();
    return;
  }

  // Map parent window as WaylandPopup cannot become a visible child of a
  // window that is not mapped.
  CHECK(parent_window(), base::NotFatalUntil::M163);
  auto weak_this = AsWeakPtr();
  if (!parent_window()->IsVisible()) {
    parent_window()->Show(false);
  }
  if (!weak_this) {
    return;
  }
  if (!parent_window() || !parent_window()->IsVisible() ||
      ObscuresSecuritySurface(GetBoundsInDIP())) {
    OnCloseRequest();
    return;
  }

  if (!CreateShellPopup() && weak_this) {
    Close();
    return;
  }
  if (!weak_this) {
    return;
  }

  connection()->Flush();
  WaylandWindow::Show(inactive);
}

void WaylandPopup::Hide() {
  if (!xdg_popup_) {
    return;
  }

  auto weak_this = AsWeakPtr();
  HideChildPopups();
  if (!weak_this || !xdg_popup_) {
    return;
  }

  // Note that the xdg_popup object should be destroyed before we touch
  // anything else in order to provide the compositor a good reference point
  // when the window contents can be frozen in case a window closing animation
  // needs to be played. Ideally, the xdg_popup object should also be
  // destroyed before any subsurface is destroyed, otherwise the window may have
  // missing contents when the compositor animates it.
  //
  // The xdg-shell spec provides another way to hide a window: attach a nil
  // buffer to the root surface. However, compositors often get it wrong, and it
  // makes sense only if the xdg_popup object is going to be reused, which is
  // not the case here.
  //
  // The parent may have had another popup shown after this one, in which case
  // its `child_popup_` refers to that popup and must not be reset.
  if (parent_window() && parent_window()->child_popup() == this) {
    parent_window()->set_child_popup(nullptr);
  }
  xdg_popup_.reset();

  // Restore the requested parent so that the next Show() starts from it.
  if (requested_parent_) {
    set_parent_window(requested_parent_.get());
    requested_parent_.reset();
  }

  WaylandWindow::Hide();
  // Mutter compositor crashes if we don't reset subsurfaces when hiding.
  if (WaylandWindow::primary_subsurface()) {
    WaylandWindow::primary_subsurface()->ResetSubsurface();
  }

  ClearInFlightRequestsSerial();
  if (auto* root = GetRootParentWindow();
      root && root->IsInBubbleAncestry(this)) {
    root->SetActiveBubble(nullptr);
    if (!weak_this) {
      return;
    }
  }

  connection()->Flush();
}

bool WaylandPopup::IsVisible() const {
  return !!xdg_popup_;
}

void WaylandPopup::SetInputRegion(
    std::optional<std::vector<gfx::Rect>> region_px) {
  root_surface()->set_input_region(std::move(region_px));
}

void WaylandPopup::SetBoundsInDIP(const gfx::Rect& bounds_dip) {
  auto* xdg_parent_window = GetXdgParentWindow();
  if (!xdg_parent_window) {
    return;
  }

  auto old_bounds_dip = GetBoundsInDIP();
  auto weak_this = AsWeakPtr();
  WaylandWindow::SetBoundsInDIP(bounds_dip);
  if (!weak_this) {
    return;
  }

  // The shell popup can be null if bounds are being fixed during
  // the initialization. See WaylandPopup::CreateShellPopup.
  if (xdg_popup_ && old_bounds_dip != bounds_dip) {
    CloseIfObscuringSecuritySurface();
    if (!weak_this || !xdg_popup_) {
      return;
    }

    auto bounds_dip_in_parent =
        wl::TranslateWindowBoundsToParentDIP(this, xdg_parent_window) -
        xdg_parent_window->GetWindowGeometryOffsetInDIP();
    bounds_dip_in_parent.Inset(
        delegate()->CalculateInsetsInDIP(GetPlatformWindowState()));

    // If Wayland moved the popup (for example, a dnd arrow icon), schedule
    // redraw as Aura doesn't do that for moved surfaces. If redraw has not been
    // scheduled and a new buffer is not attached, some compositors may not
    // apply a new state. And committing the surface without attaching a buffer
    // won't make Wayland compositor apply these new bounds.
    schedule_redraw_ = old_bounds_dip.origin() != GetBoundsInDIP().origin();

    const gfx::Rect scaled_bounds(
        gfx::ScaleToEnclosingRectIgnoringError(bounds_dip_in_parent,
                                               applied_state().ui_scale)
            .origin(),
        applied_state().geometry_size_dip);
    auto anchor = delegate()->GetOwnedWindowAnchorAndRectInDIP();
    if (anchor.has_value()) {
      anchor->anchor_rect = TranslateAnchorRect(anchor->anchor_rect);
    }

    // If ShellPopup doesn't support repositioning, the popup will be recreated
    // with new geometry applied. Availability of methods to move/resize popup
    // surfaces purely depends on a protocol. See implementations of ShellPopup
    // for more details.
    if (!xdg_popup_->SetBounds(scaled_bounds, std::move(anchor))) {
      // Always force redraw for recreated objects.
      schedule_redraw_ = true;
      // This will also close all the children windows...
      Hide();
      // ... and will result in showing them again starting with their parents.
      GetTopMostChildWindow()->Show(false);
    }
  }
}

gfx::Rect WaylandPopup::TranslateAnchorRect(const gfx::Rect& anchor_rect_dip) {
  auto* xdg_parent_window = GetXdgParentWindow();
  CHECK(xdg_parent_window);

  // The anchor rectangle must be relative to the window geometry, rather
  // than the root surface origin. See https://crbug.com/1292486.
  gfx::Rect anchor_rect(
      wl::TranslateBoundsToParentCoordinates(
          anchor_rect_dip, xdg_parent_window->GetBoundsInDIP()) -
      xdg_parent_window->GetWindowGeometryOffsetInDIP());

  // Convert `anchor_rect` to Wayland coordinates space.
  anchor_rect = gfx::ScaleToEnclosingRectIgnoringError(
      anchor_rect, applied_state().ui_scale);

  // If size is empty, set 1x1.
  if (anchor_rect.size().IsEmpty()) {
    anchor_rect.set_size({1, 1});
  }

  return anchor_rect;
}

void WaylandPopup::HandlePopupConfigure(const gfx::Rect& geometry_dip) {
  auto* xdg_parent_window = GetXdgParentWindow();
  if (!xdg_parent_window) {
    return;
  }

  // Unlike xdg_toplevel, an empty xdg_popup configure does not let the client
  // decide the size, and positioner sizes are always positive. Keep the
  // current bounds, which are already in toplevel coordinates and include the
  // decoration insets.
  if (geometry_dip.IsEmpty()) {
    pending_configure_state_.bounds_dip = GetBoundsInDIP();
    pending_configure_state_.geometry_size_dip =
        applied_state().geometry_size_dip;
    pending_configure_state_.size_px = applied_state().size_px;
    return;
  }

  // Use UI scale to scale the bounds received from the Wayland compositor as it
  // is an internal scaling factor, which the compositor is not aware of.
  pending_configure_state_.geometry_size_dip = geometry_dip.size();
  const float ui_scale = applied_state().ui_scale;
  gfx::Rect pending_bounds_dip(
      gfx::ScaleToEnclosingRectIgnoringError(geometry_dip, 1.0f / ui_scale)
          .origin(),
      gfx::ScaleToEnclosingRectIgnoringError(gfx::Rect(geometry_dip.size()),
                                             1.0f / ui_scale)
          .size());

  // The origin is relative to parent's window geometry.
  // See https://crbug.com/1292486.
  pending_configure_state_.bounds_dip =
      wl::TranslateBoundsToTopLevelCoordinates(
          pending_bounds_dip, xdg_parent_window->GetBoundsInDIP()) +
      xdg_parent_window->GetWindowGeometryOffsetInDIP();

  // Bounds are in the geometry space. Need to add decoration insets backs. Note
  // that the window state for WaylandPopup is always `kNormal` now, but we
  // check `pending_configure_state_.window_state` to make it consistent.
  const auto insets = delegate()->CalculateInsetsInDIP(
      pending_configure_state_.window_state.value_or(
          PlatformWindowState::kNormal));
  pending_configure_state_.bounds_dip->Inset(-insets);
  pending_configure_state_.size_px =
      delegate()->ConvertRectToPixels(pending_bounds_dip).size();
}

void WaylandPopup::HandleSurfaceConfigure(uint32_t serial) {
  // The compositor may have positioned the popup over a security surface, e.g.
  // when xdg_positioner constraints flipped it. Dismiss it before applying or
  // acknowledging the configure so it never maps there.
  const gfx::Rect pending_bounds_dip =
      pending_configure_state_.bounds_dip.value_or(
          GetLatestRequestedState().bounds_dip);
  if (xdg_popup_ && ObscuresSecuritySurface(pending_bounds_dip)) {
    pending_configure_state_ = PendingConfigureState();
    auto weak_this = AsWeakPtr();
    Hide();
    if (weak_this) {
      OnCloseRequest();
    }
    return;
  }

  if (schedule_redraw_) {
    auto weak_this = AsWeakPtr();
    delegate()->OnDamageRect(gfx::Rect{applied_state().size_px});
    if (!weak_this) {
      return;
    }
    schedule_redraw_ = false;
  }
  ProcessPendingConfigureState(serial);
}

void WaylandPopup::CloseIfObscuringSecuritySurface() {
  if (!xdg_popup_ ||
      (!ObscuresSecuritySurface(GetBoundsInDIP()) &&
       !ObscuresSecuritySurface(GetLatestRequestedState().bounds_dip))) {
    return;
  }
  auto weak_this = AsWeakPtr();
  Hide();
  if (weak_this) {
    OnCloseRequest();
  }
}

bool WaylandPopup::ObscuresSecuritySurface(const gfx::Rect& bounds_dip) const {
  const WaylandWindow* root = GetRootParentWindow();
  if (!root || root == this) {
    return false;
  }
  for (const WaylandBubble* bubble : root->child_bubbles()) {
    if (!bubble->is_security_surface() || !bubble->IsVisible() ||
        !bubble->GetBoundsInDIP().Intersects(bounds_dip)) {
      continue;
    }
    bool is_descendant = false;
    for (const WaylandWindow* window = parent_window(); window;
         window = window->parent_window()) {
      if (window == bubble) {
        is_descendant = true;
        break;
      }
    }
    if (!is_descendant) {
      return true;
    }
  }
  return false;
}

void WaylandPopup::OnSequencePoint(int64_t seq) {
  if (!xdg_popup()) {
    return;
  }

  // `ProcessSequencePoint()` may call `OnStateUpdate()`, which may destroy
  // `this`.
  auto weak_this = AsWeakPtr();
  ProcessSequencePoint(seq);
  if (!weak_this) {
    return;
  }
  MaybeApplyLatestStateRequest(/*force=*/false);
}

void WaylandPopup::UpdateWindowMask() {
  // Popup doesn't have a shape. Update the opaqueness.
  auto region = IsOpaqueWindow() ? std::optional<std::vector<gfx::Rect>>(
                                       {gfx::Rect(latched_state().size_px)})
                                 : std::nullopt;
  root_surface()->set_opaque_region(region);
}

base::WeakPtr<WaylandWindow> WaylandPopup::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void WaylandPopup::OnCloseRequest() {
  // Before calling OnCloseRequest, the `xdg_popup_` must become hidden and
  // only then call OnCloseRequest().
  CHECK(!xdg_popup_, base::NotFatalUntil::M163);
  WaylandWindow::OnCloseRequest();
}

bool WaylandPopup::OnInitialize(PlatformWindowInitProperties properties,
                                PlatformWindowDelegate::State* state) {
  CHECK(parent_window(), base::NotFatalUntil::M163);

  // `window_state` is always `kNormal` on WaylandPopup.
  state->window_state = PlatformWindowState::kNormal;

  state->window_scale = parent_window()->applied_state().window_scale;
  shadow_type_ = properties.shadow_type;
  return true;
}

WaylandPopup* WaylandPopup::AsWaylandPopup() {
  return this;
}

bool WaylandPopup::CanBeXdgPopupParent() const {
  return true;
}

struct xdg_surface* WaylandPopup::GetXdgSurface() const {
  return xdg_popup_ ? xdg_popup_->xdg_surface() : nullptr;
}

bool WaylandPopup::IsSurfaceConfigured() {
  return xdg_popup() ? xdg_popup()->IsConfigured() : false;
}

void WaylandPopup::SetWindowGeometry(
    const PlatformWindowDelegate::State& state) {
  if (!xdg_popup_) {
    return;
  }

  xdg_popup_->SetWindowGeometry(gfx::Rect(
      GetWindowGeometryOriginInWaylandDIP(state), state.geometry_size_dip));
}

void WaylandPopup::AckConfigure(uint32_t serial) {
  if (xdg_popup_) {
    xdg_popup_->AckConfigure(serial);
  }
}
}  // namespace ui
