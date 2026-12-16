// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/desktop_aura/desktop_window_tree_host_linux.h"

#include <list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notimplemented.h"
#include "base/scoped_observation.h"
#include "ui/aura/env.h"
#include "ui/aura/env_input_state_controller.h"
#include "ui/aura/null_window_targeter.h"
#include "ui/aura/scoped_enable_unadjusted_mouse_events.h"
#include "ui/aura/scoped_window_targeter.h"
#include "ui/aura/window.h"
#include "ui/aura/window_delegate.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/compositor.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/linux/linux_ui.h"
#include "ui/linux/window_frame_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/platform_window/extensions/system_modal_extension.h"
#include "ui/platform_window/extensions/wayland_extension.h"
#include "ui/platform_window/extensions/x11_extension.h"
#include "ui/platform_window/platform_window.h"
#include "ui/platform_window/platform_window_init_properties.h"
#include "ui/platform_window/wm/wm_move_resize_handler.h"
#include "ui/views/view_utils.h"
#include "ui/views/views_delegate.h"
#include "ui/views/widget/desktop_aura/desktop_capture_client.h"
#include "ui/views/widget/desktop_aura/window_event_filter_linux.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/frame_view_linux.h"
#include "ui/views/window/frame_view_utils_linux.h"
#include "ui/views/window/native_frame_view.h"
#include "ui/views/window/native_frame_view_linux.h"

#if BUILDFLAG(USE_ATK)
#include "ui/accessibility/platform/atk_util_auralinux.h"
#endif

namespace views {
namespace {

class SwapWithNewSizeObserverHelper : public ui::CompositorObserver {
 public:
  using HelperCallback = base::RepeatingCallback<void(const gfx::Size&)>;
  SwapWithNewSizeObserverHelper(ui::Compositor* compositor,
                                const HelperCallback& callback)
      : callback_(callback) {
    compositor_observation_.Observe(compositor);
  }

  SwapWithNewSizeObserverHelper(const SwapWithNewSizeObserverHelper&) = delete;
  SwapWithNewSizeObserverHelper& operator=(
      const SwapWithNewSizeObserverHelper&) = delete;

  ~SwapWithNewSizeObserverHelper() override = default;

 private:
  // ui::CompositorObserver:
#if BUILDFLAG(SUPPORTS_OZONE_X11)
  void OnCompositingCompleteSwapWithNewSize(ui::Compositor* compositor,
                                            const gfx::Size& size) override {
    CHECK(compositor_observation_.IsObservingSource(compositor),
          base::NotFatalUntil::M163);
    callback_.Run(size);
  }
#endif  // BUILDFLAG(SUPPORTS_OZONE_X11)

  void OnCompositingShuttingDown(ui::Compositor* compositor) override {
    CHECK(compositor_observation_.IsObservingSource(compositor),
          base::NotFatalUntil::M163);
    compositor_observation_.Reset();
  }

  base::ScopedObservation<ui::Compositor, ui::CompositorObserver>
      compositor_observation_{this};
  const HelperCallback callback_;
};

class ScopedEnableUnadjustedMouseEventsWayland
    : public aura::ScopedEnableUnadjustedMouseEvents {
 public:
  explicit ScopedEnableUnadjustedMouseEventsWayland(
      base::OnceClosure on_destroy)
      : on_destroy_(std::move(on_destroy)) {}

  ScopedEnableUnadjustedMouseEventsWayland(
      const ScopedEnableUnadjustedMouseEventsWayland&) = delete;
  ScopedEnableUnadjustedMouseEventsWayland& operator=(
      const ScopedEnableUnadjustedMouseEventsWayland&) = delete;

  ~ScopedEnableUnadjustedMouseEventsWayland() override {
    std::move(on_destroy_).Run();
  }

 private:
  base::OnceClosure on_destroy_;
};

}  // namespace

// static
const char DesktopWindowTreeHostLinux::kWindowKey[] =
    "DesktopWindowTreeHostLinux";

DesktopWindowTreeHostLinux::DesktopWindowTreeHostLinux(
    internal::NativeWidgetDelegate* native_widget_delegate,
    DesktopNativeWidgetAura* desktop_native_widget_aura)
    : DesktopWindowTreeHostPlatform(native_widget_delegate,
                                    desktop_native_widget_aura) {
  window()->SetNativeWindowProperty(kWindowKey, this);
}

DesktopWindowTreeHostLinux::~DesktopWindowTreeHostLinux() = default;

std::unique_ptr<FrameView> DesktopWindowTreeHostLinux::CreateFrameView() {
  if (ShouldUseNativeFrame()) {
    return std::make_unique<NativeFrameView>(GetWidget());
  }

  auto* linux_ui_theme = ui::LinuxUiTheme::GetForWindow(GetContentWindow());
  if (linux_ui_theme) {
    auto nav_button_provider =
        linux_ui_theme->CreateNavButtonProvider(ui::FrameType::kDefault);
    if (nav_button_provider) {
      // base::Unretained is safe: linux_ui_theme outlives this host, and the
      // callback is stored in NativeFrameViewLinux which is destroyed before
      // this host.
      auto frame_provider_getter = base::BindRepeating(
          [](ui::LinuxUiTheme* theme, DesktopWindowTreeHostLinux* host,
             bool tiled, bool maximized) -> ui::WindowFrameProvider* {
            // A solid frame is used when the platform doesn't support
            // transparency.
            const bool solid_frame = !host->ShouldWindowContentsBeTransparent();
            return theme->GetWindowFrameProvider(ui::FrameType::kDefault,
                                                 solid_frame, tiled, maximized);
          },
          base::Unretained(linux_ui_theme), base::Unretained(this));

      auto frame_view = std::make_unique<NativeFrameViewLinux>(
          GetWidget(), std::move(nav_button_provider),
          std::move(frame_provider_getter));
      frame_view->SetSupportsClientFrameShadow(
          platform_window()->CanSetDecorationInsets() &&
          Widget::IsWindowCompositingSupported());
      frame_view->InitViews();
      return frame_view;
    }
  }

  // Fallback when no native toolkit is available.
  auto frame_view = std::make_unique<FrameViewLinux>(GetWidget());
  frame_view->SetSupportsClientFrameShadow(
      platform_window()->CanSetDecorationInsets() &&
      Widget::IsWindowCompositingSupported());
  frame_view->InitViews();
  return frame_view;
}

void DesktopWindowTreeHostLinux::FrameTypeChanged() {
  DesktopWindowTreeHostPlatform::FrameTypeChanged();
  if (auto* x11_extension = GetX11Extension()) {
    x11_extension->OnFrameTypeChanged();
  }
  UpdateFrameHints();
}

gfx::Rect DesktopWindowTreeHostLinux::GetXRootWindowOuterBounds() const {
  // TODO(msisov): must be removed as soon as all X11 low-level bits are moved
  // to Ozone.
  CHECK(GetX11Extension(), base::NotFatalUntil::M163);
  return GetX11Extension()->GetXRootWindowOuterBounds();
}

void DesktopWindowTreeHostLinux::LowerWindow() {
  if (GetX11Extension()) {
    GetX11Extension()->LowerXWindow();
  } else {
    NOTIMPLEMENTED_LOG_ONCE();
  }
}

base::OnceClosure DesktopWindowTreeHostLinux::DisableEventListening() {
  // Allows to open multiple file-pickers. See https://crbug.com/678982
  modal_dialog_counter_++;
  if (modal_dialog_counter_ == 1) {
    // The modal dialog may consume any in-progress mouse or touch release, so
    // clear tracked button and press state and cancel active touches before
    // installing the null targeter. The counter is incremented first so a
    // dialog opened re-entrantly during the cleanup does not repeat it.
    auto* env = aura::Env::GetInstance();
    env->set_mouse_button_flags(0);
    env->env_controller()->ResetLeftMousePress();
    OnLostMouseGrab();
    auto weak_this = weak_factory_.GetWeakPtr();
    window()->CleanupGestureState();
    if (!weak_this) {
      return base::DoNothing();
    }
    // ScopedWindowTargeter is used to temporarily replace the event-targeter
    // with NullWindowEventTargeter to make |dialog| modal.
    targeter_for_modal_ = std::make_unique<aura::ScopedWindowTargeter>(
        window(), std::make_unique<aura::NullWindowTargeter>());
  }

  return base::BindOnce(&DesktopWindowTreeHostLinux::EnableEventListening,
                        weak_factory_.GetWeakPtr());
}

void DesktopWindowTreeHostLinux::UpdateFrameHints() {
  if (!GetContentWindow()->targeter()) {
    platform_window()->SetInputRegion(std::nullopt);
  } else {
    // Content window can have a window_targeter that allows located events fall
    // to the window underneath it. There is no window underneath the content
    // window from aura's point of view so wayland platform needs to know about
    // it.
    gfx::Rect hit_test_rect_mouse_dp{
        platform_window()->GetBoundsInDIP().size()};
    gfx::Rect hit_test_rect_touch_dp = gfx::Rect{hit_test_rect_mouse_dp};
    GetContentWindow()->targeter()->GetHitTestRects(
        GetContentWindow(), &hit_test_rect_mouse_dp, &hit_test_rect_touch_dp);
    platform_window()->SetInputRegion(std::optional<std::vector<gfx::Rect>>(
        {ConvertRectToPixels(hit_test_rect_mouse_dp)}));
  }

  // Set opaque and input regions if using FrameViewLinux with client-side
  // decorations.
  UpdateFrameRegions();
}

void DesktopWindowTreeHostLinux::OnWindowHitTestAreaChanged() {
  if (!platform_window()) {
    return;
  }
  UpdateFrameHints();
  // On Wayland, the input region is only committed with the next frame.
  if (compositor()) {
    compositor()->ScheduleFullRedraw();
  }
}

gfx::Insets DesktopWindowTreeHostLinux::CalculateInsetsInDIP(
    ui::PlatformWindowState window_state) const {
  if (window_state == ui::PlatformWindowState::kMaximized ||
      window_state == ui::PlatformWindowState::kFullScreen ||
      window_state == ui::PlatformWindowState::kMinimized) {
    return gfx::Insets();
  }

  auto* widget = GetWidget();
  if (!widget || !widget->non_client_view()) {
    return DesktopWindowTreeHostPlatform::CalculateInsetsInDIP(window_state);
  }

  auto* frame_view_linux = views::AsViewClass<FrameViewLinux>(
      widget->non_client_view()->frame_view());
  // Without client-side shadows, the frame border is opaque and part of the
  // visible window, so it is not a decoration inset.
  if (!frame_view_linux || !frame_view_linux->ShouldDrawRestoredFrameShadow()) {
    return DesktopWindowTreeHostPlatform::CalculateInsetsInDIP(window_state);
  }

  return frame_view_linux->GetRestoredFrameBorderInsets();
}

void DesktopWindowTreeHostLinux::OnCompositorEnforcedNativeFrameChanged() {
  // Replace the frame to match the decoration mode chosen by the compositor.
  auto* widget = GetWidget();
  if (widget && widget->non_client_view()) {
    widget->non_client_view()->UpdateFrame();
  }
  UpdateFrameHints();
}

void DesktopWindowTreeHostLinux::OnWindowTiledStateChanged(
    ui::WindowTiledEdges new_tiled_edges) {
  auto* widget = GetWidget();
  if (!widget || !widget->non_client_view()) {
    return;
  }

  auto* frame_view_linux = views::AsViewClass<FrameViewLinux>(
      widget->non_client_view()->frame_view());
  if (!frame_view_linux) {
    return;
  }

  frame_view_linux->SetTiled(new_tiled_edges.top || new_tiled_edges.left ||
                             new_tiled_edges.bottom || new_tiled_edges.right);
  UpdateFrameRegions();
}

void DesktopWindowTreeHostLinux::OnWindowManagerCapabilitiesChanged(
    ui::WindowManagerCapabilities new_capabilities) {
  wm_capabilities_ = new_capabilities;
  if (non_client_window_event_filter_) {
    non_client_window_event_filter_->set_wm_capabilities(new_capabilities);
  }
}

void DesktopWindowTreeHostLinux::UpdateFrameRegions() {
  auto* widget = GetWidget();
  if (!widget || !widget->non_client_view()) {
    return;
  }

  auto* frame_view_linux = views::AsViewClass<FrameViewLinux>(
      widget->non_client_view()->frame_view());
  if (!frame_view_linux) {
    return;
  }

  frame_view_linux->UpdateWindowRoundedCorners();

  auto* window = platform_window();
  if (window->GetPlatformWindowState() == ui::PlatformWindowState::kMinimized) {
    return;
  }
  float scale = device_scale_factor();
  gfx::Insets frame_insets = frame_view_linux->GetFrameBorderInsets();

  if (views::Widget::IsWindowCompositingSupported()) {
    if (frame_insets.IsEmpty()) {
      // No frame decorations, the window is maximized or fullscreen.  The
      // entire window is opaque except for a possibly translucent top area.
      gfx::Size widget_size = widget->GetWindowBoundsInScreen().size();
      gfx::Rect opaque_region_dip(widget_size);
      gfx::Insets insets;
      insets.set_top(frame_view_linux->GetTranslucentTopAreaHeight());
      opaque_region_dip.Inset(insets);
      window->SetOpaqueRegion(std::vector<gfx::Rect>(
          {gfx::ScaleToEnclosingRect(opaque_region_dip, scale)}));
    } else {
      window->SetOpaqueRegion(GetRestoredOpaqueRegion(
          frame_view_linux->GetRestoredClipRegion(), scale,
          frame_view_linux->GetTranslucentTopAreaHeight()));
    }
  }

  // Set the input region to exclude the outer shadow while preserving
  // the resize band.
  if (platform_window()->CanSetDecorationInsets() &&
      views::Widget::IsWindowCompositingSupported()) {
    if (frame_insets.IsEmpty()) {
      window->SetInputRegion(std::nullopt);
    } else {
      const gfx::Insets input_insets = frame_view_linux->GetInputInsets();
      gfx::Size widget_size = widget->GetWindowBoundsInScreen().size();
      gfx::Rect input_bounds(widget_size);
      input_bounds.Inset(frame_insets - input_insets);
      window->SetInputRegion(std::optional<std::vector<gfx::Rect>>(
          {gfx::ScaleToEnclosingRect(input_bounds, scale)}));
    }
  }
}

void DesktopWindowTreeHostLinux::OnNativeThemeUpdated(
    ui::NativeTheme* /*observed_theme*/) {
  UpdateFrameRegions();
}

void DesktopWindowTreeHostLinux::OnWindowActivated(ActivationReason reason,
                                                   aura::Window* gained_active,
                                                   aura::Window* lost_active) {
  // Transfer Wayland subsurface activation within an already-active toplevel
  // when a window inside an inactive host gains Aura activation.
  if (!base::FeatureList::IsEnabled(
          features::kOzoneBubblesUsePlatformWidgets) ||
      !gained_active || IsActive() || !platform_window()) {
    return;
  }
  if (auto* wayland_extension = ui::GetWaylandExtension(*platform_window())) {
    wayland_extension->ActivateWithinToplevel();
  }
}

void DesktopWindowTreeHostLinux::Init(const Widget::InitParams& params) {
  DesktopWindowTreeHostPlatform::Init(params);

  theme_observation_.Observe(ui::NativeTheme::GetInstanceForNativeUi());

  if (GetX11Extension() && GetX11Extension()->IsSyncExtensionAvailable()) {
    compositor_observer_ = std::make_unique<SwapWithNewSizeObserverHelper>(
        compositor(),
        base::BindRepeating(
            &DesktopWindowTreeHostLinux::OnCompleteSwapWithNewSize,
            base::Unretained(this)));
  }
}

void DesktopWindowTreeHostLinux::OnNativeWidgetCreated(
    const Widget::InitParams& params) {
  CreateNonClientEventFilter();
  DesktopWindowTreeHostPlatform::OnNativeWidgetCreated(params);
}

void DesktopWindowTreeHostLinux::OnWidgetInitDone() {
  DesktopWindowTreeHostPlatform::OnWidgetInitDone();
  if (auto* activation_client = wm::GetActivationClient(window())) {
    activation_observation_.Observe(activation_client);
  }
}

void DesktopWindowTreeHostLinux::Close() {
  activation_observation_.Reset();
  DesktopWindowTreeHostPlatform::Close();
}

void DesktopWindowTreeHostLinux::CloseNow() {
  activation_observation_.Reset();
  DesktopWindowTreeHostPlatform::CloseNow();
}

void DesktopWindowTreeHostLinux::InitModalType(
    ui::mojom::ModalType modal_type) {
  switch (modal_type) {
    case ui::mojom::ModalType::kNone:
    case ui::mojom::ModalType::kChild:
      break;
    case ui::mojom::ModalType::kWindow:
    case ui::mojom::ModalType::kSystem:
      if (auto* modal_extension =
              ui::GetSystemModalExtension(*platform_window())) {
        modal_extension->SetSystemModal(true);
      }
      break;
  }
}

void DesktopWindowTreeHostLinux::PrepareForMoveLoop(
    Widget::MoveLoopSource source) {
  if (auto* wayland_extension =
          ui::GetWaylandToplevelExtension(*platform_window())) {
    ui::mojom::DragEventSource event_source =
        (source == Widget::MoveLoopSource::kMouse)
            ? ui::mojom::DragEventSource::kMouse
            : ui::mojom::DragEventSource::kTouch;
    wayland_extension->StartWindowDraggingSessionIfNeeded(
        event_source, /*allow_system_drag=*/true);
  }
}

void DesktopWindowTreeHostLinux::SetBypassWindowManager(bool bypass) {
  if (auto* x11_extension = GetX11Extension()) {
    if (x11_extension->IsWmTiling() &&
        x11_extension->CanResetOverrideRedirect()) {
      x11_extension->SetOverrideRedirect(bypass);
    }
  }
}

Widget::MoveLoopResult DesktopWindowTreeHostLinux::RunMoveLoop(
    const gfx::Vector2d& drag_offset,
    Widget::MoveLoopSource source,
    Widget::MoveLoopEscapeBehavior escape_behavior) {
  GetContentWindow()->SetCapture();

  // DesktopWindowTreeHostLinux::RunMoveLoop() may result in |this| being
  // deleted. As an extra safety guard, keep track of |this| with a weak
  // pointer, and only call ReleaseCapture() if it still exists.
  //
  // TODO(crbug.com/40212051): Consider removing capture set/unset
  // during window drag 'n drop (detached).
  auto weak_this = weak_factory_.GetWeakPtr();

  Widget::MoveLoopResult result = DesktopWindowTreeHostPlatform::RunMoveLoop(
      drag_offset, source, escape_behavior);

  // The platform may consume the button release that ends the loop (e.g. when
  // the X11 window manager performs the move), which would leave aura::Env
  // reporting the button as held and suppress tooltips until the next click.
  // Keep the state only if capture was transferred to another window during
  // the loop, which happens when a tab drag attaches to another tab strip
  // while the button is still held.
  aura::Window* capture_window = DesktopCaptureClient::GetCaptureWindowGlobal();
  const bool capture_transferred =
      capture_window &&
      (!weak_this || !GetContentWindow()->Contains(capture_window));
  if (!capture_transferred) {
    aura::Env::GetInstance()->set_mouse_button_flags(0);
  }

  if (weak_this.get()) {
    GetContentWindow()->ReleaseCapture();
  }

  return result;
}

void DesktopWindowTreeHostLinux::DispatchEvent(ui::Event* event) {
  // In Windows, the native events sent to chrome are separated into client
  // and non-client versions of events, which we record on our LocatedEvent
  // structures. On X11/Wayland, we emulate the concept of non-client. Before we
  // pass this event to the cross platform event handling framework, we need to
  // make sure it is appropriately marked as non-client if it's in the non
  // client area, or otherwise, we can get into a state where the a window is
  // set as the |mouse_pressed_handler_| in window_event_dispatcher.cc
  // despite the mouse button being released.
  //
  // We can't do this later in the dispatch process because we share that
  // with ash, and ash gets confused about event IS_NON_CLIENT-ness on
  // events, since ash doesn't expect this bit to be set, because it's never
  // been set before. (This works on ash on Windows because none of the mouse
  // events on the ash desktop are clicking in what Windows considers to be a
  // non client area.) Likewise, we won't want to do the following in any
  // WindowTreeHost that hosts ash.
  int hit_test_code = HTNOWHERE;
  if (event->IsMouseEvent() || event->IsTouchEvent()) {
    ui::LocatedEvent* located_event = event->AsLocatedEvent();
    if (GetContentWindow() && GetContentWindow()->delegate()) {
      int flags = located_event->flags();
      gfx::PointF location = located_event->location_f();
      gfx::PointF location_in_dip =
          GetRootTransform().InverseMapPoint(location).value_or(location);
      hit_test_code = GetContentWindow()->delegate()->GetNonClientComponent(
          gfx::ToRoundedPoint(location_in_dip));
      if (hit_test_code != HTCLIENT && hit_test_code != HTNOWHERE) {
        flags |= ui::EF_IS_NON_CLIENT;
      }
      located_event->SetFlags(flags);
    }

    // While we unset the urgency hint when we gain focus, we also must remove
    // it on mouse clicks because we can call FlashFrame() on an active window.
    if (located_event->IsMouseEvent() &&
        (located_event->AsMouseEvent()->IsAnyButton() ||
         located_event->IsMouseWheelEvent())) {
      FlashFrame(false);
    }
  }

  // Prehandle the event as long as as we are not able to track if it is handled
  // or not as SendEventToSink results in copying the event and our copy of the
  // event will not set to handled unless a dispatcher or a target are
  // destroyed.
  if ((event->IsMouseEvent() || event->IsTouchEvent()) &&
      non_client_window_event_filter_) {
    non_client_window_event_filter_->HandleLocatedEventWithHitTest(
        hit_test_code, event->AsLocatedEvent());
  }

  if (!event->handled()) {
    WindowTreeHostPlatform::DispatchEvent(event);
  }
}

void DesktopWindowTreeHostLinux::OnClosed() {
  activation_observation_.Reset();
  DestroyNonClientEventFilter();
  DesktopWindowTreeHostPlatform::OnClosed();
}

void DesktopWindowTreeHostLinux::OnBoundsChanged(const BoundsChange& change) {
  // DesktopWindowTreeHostPlatform::OnBoundsChanged() may result in |this| being
  // deleted. As an extra safety guard, keep track of |this| with a weak
  // pointer, and only call UpdateFrameHints() if it still exists.
  auto weak_this = weak_factory_.GetWeakPtr();
  DesktopWindowTreeHostPlatform::OnBoundsChanged(change);

  if (weak_this.get()) {
    UpdateFrameHints();
  }
}

void DesktopWindowTreeHostLinux::OnWindowStateChanged(
    ui::PlatformWindowState old_state,
    ui::PlatformWindowState new_state) {
  auto weak_this = weak_factory_.GetWeakPtr();
  DesktopWindowTreeHostPlatform::OnWindowStateChanged(old_state, new_state);
  if (weak_this.get()) {
    UpdateFrameRegions();
  }
}

ui::X11Extension* DesktopWindowTreeHostLinux::GetX11Extension() {
  return platform_window() ? ui::GetX11Extension(*(platform_window()))
                           : nullptr;
}

const ui::X11Extension* DesktopWindowTreeHostLinux::GetX11Extension() const {
  return platform_window() ? ui::GetX11Extension(*(platform_window()))
                           : nullptr;
}

#if BUILDFLAG(USE_ATK)
bool DesktopWindowTreeHostLinux::OnAtkKeyEvent(AtkKeyEventStruct* atk_event,
                                               bool transient) {
  if (!transient && !IsActive() && !HasCapture()) {
    return false;
  }
  return ui::AtkUtilAuraLinux::HandleAtkKeyEvent(atk_event) ==
         ui::DiscardAtkKeyEvent::Discard;
}
#endif

bool DesktopWindowTreeHostLinux::IsOverrideRedirect(
    const ui::X11Extension& x11_extension) const {
  // BrowserDesktopWindowTreeHostLinux implements this for browser windows.
  return false;
}

gfx::Rect DesktopWindowTreeHostLinux::GetGuessedFullScreenSizeInPx() const {
  display::Screen* screen = display::Screen::Get();
  const display::Display display =
      screen->GetDisplayMatching(GetWindowBoundsInScreen());
  return gfx::Rect(gfx::ScaleToFlooredPoint(display.bounds().origin(),
                                            display.device_scale_factor()),
                   display.GetSizeInPixel());
}

void DesktopWindowTreeHostLinux::AddAdditionalInitProperties(
    const Widget::InitParams& params,
    ui::PlatformWindowInitProperties* properties) {
  // Set the background color on startup to make the initial flickering
  // happening between the XWindow is mapped and the first expose event
  // is completely handled less annoying. If possible, we use the content
  // window's background color, otherwise we fallback to white.
  ui::ColorId target_color;
  switch (properties->type) {
    case ui::PlatformWindowType::kBubble:
      target_color = ui::kColorBubbleBackground;
      break;
    case ui::PlatformWindowType::kTooltip:
      target_color = ui::kColorTooltipBackground;
      break;
    default:
      target_color = ui::kColorWindowBackground;
      break;
  }
  properties->background_color =
      GetWidget()->GetColorProvider()->GetColor(target_color);

  properties->icon = ViewsDelegate::GetInstance()->GetDefaultWindowIcon();

  properties->wm_class_name = params.wm_class_name;
  properties->wm_class_class = params.wm_class_class;
  properties->wm_role_name = params.wm_role_name;

  properties->wayland_app_id = params.wayland_app_id;
  properties->startup_id = params.startup_id;

  CHECK(!properties->x11_extension_delegate, base::NotFatalUntil::M163);
  properties->x11_extension_delegate = this;

  const auto* linux_ui_theme = ui::LinuxUiTheme::GetDefault();
  properties->prefer_dark_theme =
      linux_ui_theme && linux_ui_theme->PreferDarkTheme();
}

std::unique_ptr<aura::ScopedEnableUnadjustedMouseEvents>
DesktopWindowTreeHostLinux::RequestUnadjustedMovement() {
  if (!SupportsMouseLock()) {
    return nullptr;
  }
  if (++unadjusted_movement_counter_ == 1) {
    auto* wayland_extension =
        ui::GetWaylandToplevelExtension(*platform_window());
    wayland_extension->SetUseUnadjustedMovement(true);
  }
  return std::make_unique<ScopedEnableUnadjustedMouseEventsWayland>(
      base::BindOnce(&DesktopWindowTreeHostLinux::DisableUnadjustedMovement,
                     weak_factory_.GetWeakPtr()));
}

void DesktopWindowTreeHostLinux::DisableUnadjustedMovement() {
  CHECK_GT(unadjusted_movement_counter_, 0u);
  if (--unadjusted_movement_counter_ == 0 && platform_window()) {
    if (auto* wayland_extension =
            ui::GetWaylandToplevelExtension(*platform_window())) {
      wayland_extension->SetUseUnadjustedMovement(false);
    }
  }
}

bool DesktopWindowTreeHostLinux::SupportsMouseLock() {
  if (!platform_window()) {
    return false;
  }
  auto* wayland_extension = ui::GetWaylandToplevelExtension(*platform_window());
  if (!wayland_extension) {
    return false;
  }

  return wayland_extension->SupportsPointerLock();
}

void DesktopWindowTreeHostLinux::LockMouse(aura::Window* window) {
  DesktopWindowTreeHostPlatform::LockMouse(window);

  if (SupportsMouseLock()) {
    auto* wayland_extension =
        ui::GetWaylandToplevelExtension(*platform_window());
    wayland_extension->LockPointer(true /*enabled*/);
  }
}

void DesktopWindowTreeHostLinux::UnlockMouse(aura::Window* window) {
  DesktopWindowTreeHostPlatform::UnlockMouse(window);

  if (!platform_window()) {
    return;
  }
  if (auto* wayland_extension =
          ui::GetWaylandToplevelExtension(*platform_window())) {
    wayland_extension->LockPointer(false /*enabled*/);
  }
}

void DesktopWindowTreeHostLinux::OnCompleteSwapWithNewSize(
    const gfx::Size& size) {
  if (GetX11Extension()) {
    GetX11Extension()->OnCompleteSwapAfterResize(size);
  }
}

void DesktopWindowTreeHostLinux::CreateNonClientEventFilter() {
  CHECK(!non_client_window_event_filter_, base::NotFatalUntil::M163);
  non_client_window_event_filter_ = std::make_unique<WindowEventFilterClass>(
      this, GetWmMoveResizeHandler(*platform_window()));
  non_client_window_event_filter_->set_wm_capabilities(wm_capabilities_);
}

void DesktopWindowTreeHostLinux::DestroyNonClientEventFilter() {
  non_client_window_event_filter_.reset();
}

void DesktopWindowTreeHostLinux::OnLostMouseGrab() {
  dispatcher()->OnHostLostMouseGrab();
}

void DesktopWindowTreeHostLinux::EnableEventListening() {
  CHECK_GT(modal_dialog_counter_, 0UL, base::NotFatalUntil::M163);
  if (!--modal_dialog_counter_) {
    targeter_for_modal_.reset();
  }
}

// static
DesktopWindowTreeHost* DesktopWindowTreeHost::Create(
    internal::NativeWidgetDelegate* native_widget_delegate,
    DesktopNativeWidgetAura* desktop_native_widget_aura) {
  return new DesktopWindowTreeHostLinux(native_widget_delegate,
                                        desktop_native_widget_aura);
}

}  // namespace views
