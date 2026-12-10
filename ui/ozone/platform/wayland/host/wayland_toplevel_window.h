// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_TOPLEVEL_WINDOW_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_TOPLEVEL_WINDOW_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <ostream>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-shared.h"
#include "ui/display/types/native_display_delegate.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/ozone/platform/wayland/host/wayland_output.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/host/xdg_session.h"
#include "ui/ozone/public/platform_session_manager.h"
#include "ui/platform_window/extensions/system_modal_extension.h"
#include "ui/platform_window/extensions/wayland_extension.h"
#include "ui/platform_window/extensions/workspace_extension.h"
#include "ui/platform_window/extensions/workspace_extension_delegate.h"
#include "ui/platform_window/wm/wm_move_loop_handler.h"
#include "ui/platform_window/wm/wm_move_resize_handler.h"

namespace views::corewm {
enum class TooltipTrigger;
}  // namespace views::corewm

namespace ui {

class GtkSurface1;
class OrgKdeKwinAppmenu;
class XdgToplevel;

class WaylandToplevelWindow : public WaylandWindow,
                              public WmMoveResizeHandler,
                              public WmMoveLoopHandler,
                              public WaylandToplevelExtension,
                              public WorkspaceExtension,
                              public SystemModalExtension,
                              public XdgSession::Observer {
 public:
  WaylandToplevelWindow(PlatformWindowDelegate* delegate,
                        WaylandConnection* connection);
  WaylandToplevelWindow(const WaylandToplevelWindow&) = delete;
  WaylandToplevelWindow& operator=(const WaylandToplevelWindow&) = delete;
  ~WaylandToplevelWindow() override;

  XdgToplevel* xdg_toplevel() const { return xdg_toplevel_.get(); }

  // Sets the window's origin.
  void SetOrigin(const gfx::Point& origin);

  // Notify that this window's active state may change.
  void UpdateActivationState();

  WaylandBubble* active_bubble() const { return active_bubble_; }
  void SetActiveBubble(WaylandBubble* bubble);
  bool IsInBubbleAncestry(const WaylandWindow* window) const;

  bool use_unadjusted_movement() const { return use_unadjusted_movement_; }

  // WaylandWindow overrides:
  void SetBoundsInDIP(const gfx::Rect& bounds_dip) override;
  void UpdateWindowScale(bool update_bounds) override;
  WaylandToplevelWindow* AsWaylandToplevelWindow() override;
  const WaylandToplevelWindow* AsWaylandToplevelWindow() const override;

  // Configure related:
  void HandleToplevelConfigure(int32_t width,
                               int32_t height,
                               const WindowStates& window_states) override;
  void HandleToplevelConfigureWithOrigin(
      int32_t x,
      int32_t y,
      int32_t width,
      int32_t height,
      const WindowStates& window_states) override;
  void HandleToplevelWmCapabilities(
      const WindowManagerCapabilities& capabilities);
  void HandleSurfaceConfigure(uint32_t serial) override;
  void OnCloseRequest() override;
  uint32_t DispatchEvent(const PlatformEvent& event) override;
  void OnSequencePoint(int64_t seq) override;
  void OnFrameCommitted(int64_t seq) override;
  bool IsSurfaceConfigured() override;
  void AckConfigure(uint32_t serial) override;

  bool OnInitialize(PlatformWindowInitProperties properties,
                    PlatformWindowDelegate::State* state) override;
  bool IsActive() const override;
  bool IsSuspended() const override;
  void OnFrameCallbackOcclusionChanged() override;
  void SetWindowGeometry(const PlatformWindowDelegate::State& state) override;
  base::WeakPtr<WaylandWindow> AsWeakPtr() override;
  void OnEnteredOutputsChanged() override;

  // WmDragHandler:
  bool ShouldReleaseCaptureForDrag(ui::OSExchangeData* data) const override;

  // WmMoveResizeHandler
  void DispatchHostWindowDragMovement(
      int hittest,
      const gfx::Point& pointer_location_in_px) override;

  // PlatformWindow:
  void Show(bool inactive) override;
  void Hide() override;
  bool IsVisible() const override;
  void SetTitle(const std::u16string& title) override;
  void SetWindowClass(const std::string& wm_class_name,
                      const std::string& wm_class_class,
                      const std::string& wayland_app_id) override;
  void SetFullscreen(bool fullscreen, int64_t target_display_id) override;
  void Maximize() override;
  void Minimize() override;
  void Restore() override;
  void ShowWindowControlsMenu(const gfx::Point& point) override;
  void Activate() override;
  void SetWindowIcons(const gfx::ImageSkia& window_icon,
                      const gfx::ImageSkia& app_icon) override;
  void SizeConstraintsChanged() override;
  // `SetZOrderLevel()` must be called on `z_order_` in
  // `SetUpShellIntegration()`.
  void SetZOrderLevel(ZOrderLevel order) override;
  ZOrderLevel GetZOrderLevel() const override;
  std::string GetWindowUniqueId() const override;
  // SetUseNativeFrame and ShouldUseNativeFrame decide on
  // xdg-decoration mode for a window.
  void SetUseNativeFrame(bool use_native_frame) override;
  bool ShouldUseNativeFrame() const override;
  bool ShouldUpdateWindowShape() const override;
  bool CanSetDecorationInsets() const override;
  void OnDecorationInsetsChanged() override;
  void SetOpaqueRegion(
      std::optional<std::vector<gfx::Rect>> region_px) override;
  void SetInputRegion(std::optional<std::vector<gfx::Rect>> region_px) override;
  bool IsClientControlledWindowMovementSupported() const override;
  std::optional<bool> GetCompositorEnforcedNativeFrame() const override;
  void SetGtkApplicationDBusProperties(
      const std::string& unique_bus_name,
      const std::string& application_object_path) override;

  // Called on zxdg_toplevel_decoration_v1.configure with the decoration mode
  // chosen by the compositor.
  void OnDecorationModeConfigured(bool server_side);

  // WmMoveLoopHandler:
  bool RunMoveLoop(const gfx::Vector2d& drag_offset) override;
  void EndMoveLoop() override;

  // WaylandToplevelExtension:
  void StartWindowDraggingSessionIfNeeded(
      ui::mojom::DragEventSource event_source,
      bool allow_system_drag) override;
  bool SupportsPointerLock() override;
  void LockPointer(bool enabled) override;
  void SetUseUnadjustedMovement(bool enabled) override;
  void SetAppmenu(const std::string& service_name,
                  const std::string& object_path) override;
  void UnsetAppmenu() override;

  // WorkspaceExtension:
  std::string GetWorkspace() const override;
  void SetVisibleOnAllWorkspaces(bool always_visible) override;
  bool IsVisibleOnAllWorkspaces() const override;
  void SetWorkspaceExtensionDelegate(
      WorkspaceExtensionDelegate* delegate) override;

  // SystemModalExtension:
  void SetSystemModal(bool modal) override;

  void DumpState(std::ostream& out) const override;

  // XdgSession::Observer:
  void OnSessionDestroying() override;

 private:
  enum class FullscreenState { kNone, kCompositor, kClient };

  // XdgToplevelSession instances are owned by toplevel windows, given their
  // close lifecycle, though ownership might be transferred to the associated
  // XdgSession, during removals, for example. To make this relationship more
  // explicit and keep the public API clean and concise, friendship is used
  // here. See XdgSession::RemoveToplevel for further context.
  friend class XdgSession;
  std::unique_ptr<XdgToplevelSession> TakeToplevelSession() {
    return std::move(toplevel_session_);
  }
  std::string session_id() const {
    return session_data_ ? session_data_->session_id : "";
  }
  int32_t session_toplevel_id() const {
    return session_data_ ? session_data_->window_id : 0;
  }

  // WaylandWindow protected overrides:
  // Calls UpdateWindowShape, set_input_region and set_opaque_region for this
  // toplevel window.
  void UpdateWindowMask() override;
  void OnStateRequestApplied(const PlatformWindowDelegate::State& old_state,
                             const PlatformWindowDelegate::State& new_state,
                             int64_t viz_seq,
                             bool from_client) override;

  void TriggerStateChanges(PlatformWindowState window_state,
                           int64_t fullscreen_display_id);

  // Sets the new window `state` to the window. `target_display_id` gets ignored
  // unless the state is `PlatformWindowState::kFullscreen`.
  void SetWindowState(PlatformWindowState state,
                      int64_t target_display_id = display::kInvalidDisplayId);

  bool ShouldTriggerStateChange(PlatformWindowState state,
                                int64_t target_display_id) const;

  // Sends set_minimized and a wl_display.sync to track when the compositor has
  // processed it.
  void SendSetMinimized();

  // wl_callback_listener callback for `minimize_sync_callback_`.
  static void OnMinimizeSyncDone(void* data,
                                 wl_callback* callback,
                                 uint32_t time);

  // Sends set_fullscreen and a wl_display.sync to track when the compositor has
  // processed it.
  void SendSetFullscreen(int64_t fullscreen_display_id);
  void SendUnsetFullscreen();

  // Computes the platform window state for an xdg_toplevel configure and
  // updates `fullscreen_state_`, `previously_maximized_` and
  // `last_configured_window_state_`.
  PlatformWindowState UpdateConfiguredWindowState(
      int32_t width_dip,
      int32_t height_dip,
      const WindowStates& window_states);

  // applied_state().window_state, except that compositor-initiated fullscreen
  // mapped to kMaximized is kFullScreen.
  PlatformWindowState GetRawAppliedWindowState() const;

  // wl_callback_listener callback for `fullscreen_sync_callback_`.
  static void OnFullscreenSyncDone(void* data,
                                   wl_callback* callback,
                                   uint32_t time);

  // Sends a wl_display.sync after committing a client-resized frame to track
  // when the compositor has processed the updated window geometry.
  void SendBoundsSync();

  // wl_callback_listener callback for `bounds_sync_callback_`.
  static void OnBoundsSyncDone(void* data,
                               wl_callback* callback,
                               uint32_t time);

  void ClearPendingBoundsSync();

  // We want to remember whether it was previously maximized, for cases like
  // restoring from fullscreen or compositor-initiated tiling, so we can
  // restore back to the correct state.
  void UpdatePreviouslyMaximized(PlatformWindowState previous_state,
                                 PlatformWindowState new_state);

  // Activates the surface using XDG activation given an activation token.
  void ActivateWithToken(std::string token);

  // Destroys the xdg_toplevel right away, see Hide().
  void HideNow();

  // Runs a Hide() that was deferred until an activation token request
  // completed.
  void OnDeferredHide();

  // Runs or resends a Minimize() that was requested before the toplevel was
  // mapped.
  void MaybeMinimizeOnMap();

  // Whether this toplevel restores a toplevel of a session.
  bool IsRestoredFromSession() const;

  WaylandOutput* GetWaylandOutputForDisplayId(int64_t display_id);

  // Creates and initializes the underlying xdg_toplevel surface, which
  // is the protocol object the makes it possible for this map this as a
  // toplevel window.
  bool CreateXdgToplevel();

  WmMoveResizeHandler* AsWmMoveResizeHandler();

  // Propagates the minimum size and maximum size to the ShellToplevel.
  void SetSizeConstraints();

  // Initializes additional shell integration, if the appropriate interfaces are
  // available.
  void SetUpShellIntegration();

  // Sets decoration mode for a window.
  void OnDecorationModeChanged();

  // Issues session management requests, if needed, at mapping- and
  // configure-time stages of the toplevel window initialization.
  void UpdateSessionStateIfNeeded();

  // Try to announce the appmenu associated with this toplevel, if there's any.
  void TryAnnounceAppmenu();

  void MaybeUpdateOcclusionState();

  // Sends the GTK application D-Bus properties, if there are any.
  void TryAnnounceGtkApplicationDBusProperties();

  // Declared before `xdg_toplevel_` so that the toplevel role is destroyed
  // first, which lets compositors (e.g. KWin) save the toplevel's state in the
  // session.
  std::unique_ptr<XdgToplevelSession> toplevel_session_;

  // Whether UpdateSessionStateIfNeeded has run for this window.
  bool session_state_updated_ = false;

  std::unique_ptr<XdgToplevel> xdg_toplevel_;

  // True if it's maximized before requesting the window state change from the
  // client.
  bool previously_maximized_ = false;

  // The window state carried by the last xdg_toplevel configure, independent of
  // states the client applied without waiting for the compositor. Any
  // xdg_toplevel fullscreen is kFullScreen here, even when it maps to
  // kMaximized.
  PlatformWindowState last_configured_window_state_ =
      PlatformWindowState::kUnknown;

  FullscreenState fullscreen_state_ = FullscreenState::kNone;

  bool pending_minimize_ = false;

  // Set when Minimize() is called before the toplevel is mapped. Some
  // compositors (e.g. Weston) ignore set_minimized for unmapped toplevels, so
  // it is sent (again) once the first buffer has been committed.
  bool minimize_on_map_ = false;

  // Whether a frame with a root surface buffer has been committed since the
  // toplevel was created, i.e. whether it is mapped.
  bool root_buffer_committed_ = false;

  // Set while the compositor has not yet processed the last set_minimized
  // request. Configures received in the meantime were sent before the
  // compositor minimized the window, so their activated state must not be
  // taken to mean that the window was restored.
  wl::Object<wl_callback> minimize_sync_callback_;

  // Set while the compositor has not yet processed the last set_fullscreen
  // request. Configures received in the meantime were sent before the
  // compositor fullscreened the window, so their non-fullscreen state must not
  // be taken to mean that fullscreen was exited.
  wl::Object<wl_callback> fullscreen_sync_callback_;

  // Tracks window geometries sent to the compositor prior to an uncommitted or
  // un-synced client-initiated resize. Compositors such as Mutter echo the last
  // committed window geometry on state-only configures (e.g. activation), so
  // configures carrying one of these sizes before the resized frame commits and
  // syncs must not overwrite the client-requested bounds.
  gfx::Size last_sent_geometry_size_dip_;
  std::vector<gfx::Size> stale_geometry_sizes_dip_;
  std::optional<int64_t> pending_bounds_viz_seq_;
  wl::Object<wl_callback> bounds_sync_callback_;

  bool is_active_ = false;
  bool is_xdg_active_ = false;
  bool is_suspended_ = false;
  PlatformWindowOcclusionState occlusion_state_ =
      PlatformWindowOcclusionState::kUnknown;

  // Authoritative active subsurface bubble in this toplevel's window tree.
  // Cleared when the toplevel loses OS activation.
  raw_ptr<WaylandBubble> active_bubble_ = nullptr;
  uint64_t bubble_activation_epoch_ = 0;

  // Id of the chromium app passed through
  // PlatformWindowInitProperties::wm_class_name. This is used by Wayland
  // compositor to identify the app, unite it's windows into the same stack of
  // windows and find *.desktop file to set various preferences including icons.
  std::string app_id_;

  // Title of the ShellToplevel.
  std::u16string window_title_;

  // When use_native_frame is false, client-side decoration is set.
  // When use_native_frame is true, server-side decoration is set.
  bool use_native_frame_ = false;
  // Set when the frame type changes, until the next configure. The frame
  // insets change with the frame type, so the next configure derives the
  // bounds from the window geometry size if the compositor leaves the size to
  // the client.
  bool frame_type_changed_ = false;

  // The decoration mode last requested with `set_mode`, i.e. the client's
  // preference. `use_native_frame_` follows the mode configured by the
  // compositor, which may differ.
  bool requested_native_frame_ = false;

  std::optional<std::vector<gfx::Rect>> opaque_region_px_;
  std::optional<std::vector<gfx::Rect>> input_region_px_;

  // Current modal status.
  bool system_modal_ = false;

  // Whether this window requested unadjusted relative pointer movement.
  bool use_unadjusted_movement_ = false;

  // The desk index for the window.
  // If |workspace_| is -1, window is visible on all workspaces.
  std::optional<int> workspace_ = std::nullopt;

  // The z order for the window.
  ZOrderLevel z_order_ = ZOrderLevel::kNormal;

  // Activation will only be done if the surface is configured.
  // If it is requested before, it is stored and executed in ack configure.
  std::optional<std::string> pending_configure_activation_token_ = std::nullopt;

  // Set while Hide() is deferred until an activation token requested on behalf
  // of this window has been used. See Hide(). Configure, close and input
  // events are ignored meanwhile, as the delegate considers the window hidden
  // and may already be tearing down.
  bool hide_deferred_ = false;

  // Set while HideNow() hides children; makes IsVisible() false and guards
  // against re-entrant hiding and bubble activation.
  bool hiding_ = false;

  raw_ptr<WorkspaceExtensionDelegate> workspace_extension_delegate_ = nullptr;

  gfx::ImageSkia initial_icon_;

  std::optional<PlatformSessionWindowData> session_data_;
  raw_ptr<XdgSession> session_;
  base::ScopedObservation<XdgSession, XdgSession::Observer> session_observer_{
      this};

  // Global application menu integration.
  std::unique_ptr<OrgKdeKwinAppmenu> appmenu_;
  std::string appmenu_service_name_;
  std::string appmenu_object_path_;

  // GNOME Shell integration. `gtk_surface1_` lives as long as the root
  // surface: gtk_shell1 allows only one gtk_surface1 per wl_surface, and
  // compositors with gtk_shell1 older than version 4 cannot release it.
  std::unique_ptr<GtkSurface1> gtk_surface1_;
  std::string gtk_unique_bus_name_;
  std::string gtk_application_object_path_;

  // The last known result of GetPreferredEnteredOutputId(), used to notify the
  // delegate when the window moves to another output.
  std::optional<WaylandOutput::Id> last_preferred_entered_output_id_;

  base::WeakPtr<WaylandToplevelWindow> parent_toplevel_;

  // Dedicated to in-flight xdg_activation token requests (ActivateWithToken).
  // Invalidated on Minimize() so stale activation callbacks cannot unminimize
  // the window.
  base::WeakPtrFactory<WaylandToplevelWindow> activation_weak_ptr_factory_{
      this};
  base::WeakPtrFactory<WaylandToplevelWindow> weak_ptr_factory_{this};
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_TOPLEVEL_WINDOW_H_
