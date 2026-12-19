// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/render_widget_host_view_mac.h"

#import <Carbon/Carbon.h>

#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/mac/mac_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/ranges.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#import "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "components/device_event_log/device_event_log.h"
#include "components/input/cursor_manager.h"
#import "components/input/events_helper.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "components/input/render_widget_host_view_input.h"
#include "components/input/web_input_event_builders_mac.h"
#include "components/remote_cocoa/browser/ns_view_ids.h"
#include "components/remote_cocoa/common/application.mojom.h"
#include "components/viz/common/features.h"
#include "components/viz/common/switches.h"
#import "content/app_shim_remote_cocoa/render_widget_host_ns_view_bridge.h"
#import "content/app_shim_remote_cocoa/render_widget_host_view_cocoa.h"
#include "content/browser/renderer_host/input/motion_event_web.h"
#import "content/browser/renderer_host/input/synthetic_gesture_target_mac.h"
#include "content/browser/renderer_host/render_view_host_delegate.h"
#include "content/browser/renderer_host/render_view_host_impl.h"
#include "content/browser/renderer_host/render_widget_helper.h"
#include "content/browser/renderer_host/render_widget_host_delegate.h"
#import "content/browser/renderer_host/text_input_client_mac.h"
#include "content/browser/renderer_host/unbounded_surface_window_mac.h"
#include "content/browser/renderer_host/visible_time_request_trigger.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_plugin_guest_manager.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/page_visibility_state.h"
#include "media/base/media_switches.h"
#include "skia/ext/platform_canvas.h"
#include "skia/ext/skia_utils_mac.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/mojom/input/input_handler.mojom.h"
#include "ui/accessibility/platform/ax_platform_node.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#import "ui/accessibility/platform/browser_accessibility_cocoa.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#import "ui/base/clipboard/clipboard_util_mac.h"
#include "ui/base/cocoa/animation_utils.h"
#include "ui/base/cocoa/cocoa_base_utils.h"
#include "ui/base/cocoa/cursor_accessibility_scale_factor.h"
#include "ui/base/cocoa/remote_accessibility_api.h"
#import "ui/base/cocoa/secure_password_input.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/ime/mojom/text_input_state.mojom.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/mojom/attributed_string.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/display.h"
#include "ui/display/display_util.h"
#include "ui/display/screen.h"
#include "ui/events/blink/blink_event_util.h"
#include "ui/events/blink/did_overscroll_params.h"
#include "ui/events/cocoa/cocoa_event_utils.h"
#include "ui/events/gesture_detection/gesture_provider_config_helper.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_keyboard_layout_map.h"
#include "ui/events/velocity_tracker/motion_event.h"
#include "ui/gfx/apple/owned_objc.h"
#include "ui/gfx/geometry/dip_util.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/geometry/transform_util.h"
#include "ui/gfx/geometry/vector2d_f.h"
#include "ui/gfx/mac/coordinate_conversion.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/menus/cocoa/text_services_context_menu.h"

using blink::WebGestureEvent;
using blink::WebInputEvent;
using blink::WebMouseEvent;
using blink::WebTouchEvent;
using input::ScopedInputDispatchPin;

namespace content {

namespace {

// If enabled, when the text input state changes `[NSApp updateWindows]` is
// called after a delay. This is done as `updateWindows` can be quite
// costly, and if the text input state is changing rapidly there is no need to
// update it immediately.
BASE_FEATURE(kDelayUpdateWindowsAfterTextInputStateChanged,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, throttles resize IPCs on Mac to prevent jank during window
// resize.
BASE_FEATURE(kThrottleResizeIpc, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, RenderWidgetHostViewMac::HasFocus() returns false if it is in
// a non-key NSWindow. This aligns with Aura behavior. crbug.com/441089142.
BASE_FEATURE(kRWHVMacHasFocusReturnsFalseForNonKeyWindow,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Extract any events in `visible_time_request` that should go to the
// DelegatedFrameHost and sends them to `delegated_frame_host`. Modifies
// `visible_time_request` in place.
void SendVisibleTimeRequestToDelegatedFrameHost(
    blink::RecordContentToVisibleTimeRequest& visible_time_request,
    DelegatedFrameHost* delegated_frame_host,
    bool has_saved_frame) {
  CHECK(delegated_frame_host);
  std::optional<blink::RecordContentToVisibleTimeRequest> delegated_request;
  // If there's already a Surface available, send all tab switch events to
  // the DelegatedFrameHost. ContentToVisibleTimeRecorder will use the
  // ".WithSavedFrame" suffix for the ones with `had_saved_frame_at_start`,
  // and a ".NoSavedFrames_*" suffix for the rest.
  if (has_saved_frame) {
    delegated_request = visible_time_request.ExtractAllTabSwitchEvents();
  } else {
    delegated_request =
        visible_time_request.ExtractTabSwitchEventsWithSavedFrame();
  }

  if (delegated_request) {
    delegated_frame_host->RequestSuccessfulPresentationTimeForNextFrame(
        std::move(*delegated_request));
  }
}

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// BrowserCompositorMacClient, public:

SkColor RenderWidgetHostViewMac::BrowserCompositorMacGetGutterColor() const {
  // When making an element on the page fullscreen the element's background
  // may not match the page's, so use black as the gutter color to avoid
  // flashes of brighter colors during the transition.
  if (host() && host()->delegate() && host()->delegate()->IsFullscreen()) {
    return SK_ColorBLACK;
  }
  return last_frame_root_background_color_;
}

void RenderWidgetHostViewMac::OnFrameTokenChanged(
    uint32_t frame_token,
    base::TimeTicks activation_time) {
  OnFrameTokenChangedForView(frame_token, activation_time);
}

void RenderWidgetHostViewMac::DestroyCompositorForShutdown() {
  // When RenderWidgetHostViewMac was owned by an NSView, this function was
  // necessary to ensure that the ui::Compositor did not outlive the
  // infrastructure that was needed to support it.
  // https://crbug.com/805726
  DestroyOrDefer();
}

bool RenderWidgetHostViewMac::OnBrowserCompositorSurfaceIdChanged() {
  if (!host()) {
    return false;
  }
  return host()->SynchronizeVisualProperties();
}

std::vector<viz::SurfaceId>
RenderWidgetHostViewMac::CollectSurfaceIdsForEviction() {
  if (!host()) {
    return {};
  }
  return host()->CollectSurfaceIdsForEviction();
}

display::ScreenInfo RenderWidgetHostViewMac::GetCurrentScreenInfo() const {
  return screen_infos_.current();
}

void RenderWidgetHostViewMac::SetCurrentDeviceScaleFactor(
    float device_scale_factor) {
  // TODO(crbug.com/40229152): does this need to be upscaled by
  // scale_override_for_capture_ for HiDPI capture mode?
  screen_infos_.mutable_current().device_scale_factor = device_scale_factor;
}

bool RenderWidgetHostViewMac::ShouldUseDefaultDeadlineOnResize() const {
  return use_default_deadline_on_resize_ || remote_ns_view_.is_bound();
}

////////////////////////////////////////////////////////////////////////////////
// AcceleratedWidgetMacNSView, public:

void RenderWidgetHostViewMac::AcceleratedWidgetCALayerParamsUpdated(
    gfx::CALayerParams ca_layer_params) {
  // Set the background color for the root layer from the frame that just
  // swapped. See RenderWidgetHostViewAura for more details. Note that this is
  // done only after the swap has completed, so that the background is not set
  // before the frame is up.
  SetBackgroundLayerColor(last_frame_root_background_color_);

  // Update the contents that the NSView is displaying.
  ns_view_->SetCALayerParams(std::move(ca_layer_params));
}

////////////////////////////////////////////////////////////////////////////////
// views::AccessibilityFocusOverrider::Client:
id RenderWidgetHostViewMac::GetAccessibilityFocusedUIElement() {
  // If content is overlayed with a focused popup from native UI code, this
  // getter must return the current menu item as the focused element, rather
  // than the focus within the content. An example of this occurs with the
  // Autofill feature, where focus is actually still in the textbox although
  // the UX acts as if focus is in the popup.
  gfx::NativeViewAccessible popup_focus_override =
      ui::AXPlatformNode::GetPopupFocusOverride();
  if (popup_focus_override) {
    return popup_focus_override.Get();
  }

  ui::BrowserAccessibilityManager* manager =
      host()->GetRootBrowserAccessibilityManager();
  if (manager) {
    ui::BrowserAccessibility* focused_item = manager->GetFocus();
    CHECK(focused_item, base::NotFatalUntil::M152);
    if (focused_item) {
      return base::apple::ObjCCastStrict<BrowserAccessibilityCocoa>(
          focused_item->GetNativeViewAccessible().Get());
    }
  }
  return nil;
}

///////////////////////////////////////////////////////////////////////////////
// RenderWidgetHostViewMac, public:

RenderWidgetHostViewMac::RenderWidgetHostViewMac(RenderWidgetHost* widget)
    : RenderWidgetHostViewBase(widget),
      mouse_wheel_phase_handler_(this),
      is_loading_(false),
      popup_parent_host_view_(nullptr),
      popup_child_host_view_(nullptr),
      gesture_provider_(base::MakeRefCounted<ui::FilteredGestureProvider>(
          ui::GetGestureProviderConfig(
              ui::GestureProviderConfigType::CURRENT_PLATFORM),
          this)),
      accessibility_focus_overrider_(this),
      ns_view_id_(remote_cocoa::GetNewNSViewId()),
      weak_factory_(this) {
  // The NSView is on the other side of |ns_view_|.
  in_process_ns_view_bridge_ =
      std::make_unique<remote_cocoa::RenderWidgetHostNSViewBridge>(this, this,
                                                                   ns_view_id_);
  ns_view_ = in_process_ns_view_bridge_.get();

  // Guess that the initial screen we will be on is the screen of the current
  // window (since that's the best guess that we have, and is usually right).
  // https://crbug.com/357443
  auto* screen = display::Screen::Get();
  screen_infos_ = screen->GetScreenInfosNearestDisplay(
      screen->GetDisplayNearestWindow(gfx::NativeWindow(NSApp.keyWindow)).id());
  original_screen_infos_ = screen_infos_;

  viz::FrameSinkId frame_sink_id = host()->GetFrameSinkId();

  browser_compositor_ = std::make_unique<BrowserCompositorMac>(
      this, this, host()->IsHidden(), frame_sink_id);
  CHECK(![GetInProcessNSView() window], base::NotFatalUntil::M152);

  host()->SetView(this);

  RenderWidgetHostOwnerDelegate* owner_delegate = host()->owner_delegate();
  if (owner_delegate) {
    // TODO(mostynb): actually use prefs.  Landing this as a separate CL
    // first to rebaseline some unreliable web tests.
    // NOTE: This will not be run for child frame widgets, which do not have
    // an owner delegate and won't get a RenderViewHost here.
    std::ignore = owner_delegate->GetWebkitPreferencesForWidget();
  }

  cursor_manager_ = std::make_unique<input::CursorManager>(this);
  // Start observing changes to the system's cursor accessibility scale factor,
  // and when it changes, notify the renderers that there is a new value to
  // synchronize.
  cursor_scale_observer_ =
      [CursorAccessibilityScaleFactorNotifier.sharedNotifier addObserver:^{
        host()->SynchronizeVisualProperties();
      }];

  if (GetTextInputManager()) {
    GetTextInputManager()->AddObserver(this);
  }

  host()->render_frame_metadata_provider()->AddObserver(this);
}

RenderWidgetHostViewMac::~RenderWidgetHostViewMac() {
  ShutdownAndDisconnect();
}

void RenderWidgetHostViewMac::MigrateNSViewBridge(
    remote_cocoa::mojom::Application* remote_cocoa_application,
    uint64_t parent_ns_view_id) {
  // Destroy the previous remote accessibility element.
  remote_window_accessible_ = nil;

  // Reset `ns_view_` before resetting `remote_ns_view_` to avoid dangling
  // pointers. `ns_view_` gets reinitialized later in this method.
  ns_view_ = nullptr;

  // Disconnect from the previous bridge (this will have the effect of
  // destroying the associated bridge), and close the receiver (to allow it
  // to be re-bound). Note that |in_process_ns_view_bridge_| remains valid.
  remote_ns_view_client_receiver_.reset();
  if (remote_ns_view_)
    remote_ns_view_->Destroy();
  remote_ns_view_.reset();

  // Enable accessibility focus overriding for remote NSViews.
  accessibility_focus_overrider_.SetAppIsRemote(remote_cocoa_application !=
                                                nullptr);

  // If no host is specified, then use the locally hosted NSView.
  if (!remote_cocoa_application) {
    ns_view_ = in_process_ns_view_bridge_.get();
    // Observe local Screen info, to correspond with the locally hosted NSView.
    // This condition is triggered during init within a locally hosted NSView,
    // and when a remote view is migrated into a locally hosted NSView. Since
    // the bridge adds itself as an observer during construction, it may already
    // be an observer, and calling AddObserver here would cause a CHECK to fail.
    // To workaround that case, this code removes the observer first, which is a
    // safe no-op if the bridge is already not an observer.
    // TODO(crbug.com/40179941): Maybe recreate `in_process_ns_view_bridge_`?
    display::Screen::Get()->RemoveObserver(in_process_ns_view_bridge_.get());
    display::Screen::Get()->AddObserver(in_process_ns_view_bridge_.get());
    return;
  }

  // Unbounded surfaces are not supported for remote NSViews (e.g. PWAs).
  DCHECK(!unbounded_surface_controller().HasActiveSurface());

  mojo::PendingAssociatedRemote<remote_cocoa::mojom::RenderWidgetHostNSViewHost>
      client = remote_ns_view_client_receiver_.BindNewEndpointAndPassRemote();
  mojo::PendingAssociatedReceiver<remote_cocoa::mojom::RenderWidgetHostNSView>
      view_receiver = remote_ns_view_.BindNewEndpointAndPassReceiver();

  // Cast from PendingAssociatedRemote<mojom::RenderWidgetHostNSViewHost> and
  // mojo::PendingAssociatedReceiver<mojom::RenderWidgetHostNSView> to the
  // public interfaces accepted by the application.
  // TODO(ccameron): Remove the need for this cast.
  // https://crbug.com/888290
  mojo::PendingAssociatedRemote<remote_cocoa::mojom::StubInterface> stub_client(
      client.PassHandle(), 0);
  mojo::PendingAssociatedReceiver<remote_cocoa::mojom::StubInterface>
      stub_bridge_receiver(view_receiver.PassHandle());
  remote_cocoa_application->CreateRenderWidgetHostNSView(
      ns_view_id_, std::move(stub_client), std::move(stub_bridge_receiver));

  ns_view_ = remote_ns_view_.get();

  // New remote NSViews start out as visible, make sure we hide it if it is
  // supposed to be hidden already.
  if (!is_visible_) {
    remote_ns_view_->SetVisible(false);
  }

  // Re-send the current text input state to the new NSView bridge. This is
  // necessary because the text input state may have been set before the
  // migration (e.g., when a PWA launches with an auto-focused text field).
  // Without this, the new NSView's inputContext will return nil because
  // _textInputType remains TEXT_INPUT_TYPE_NONE, causing emoji picker and
  // other IME features to fail. See https://crbug.com/478659019.
  if (text_input_manager_) {
    const ui::mojom::TextInputState* state =
        text_input_manager_->GetTextInputState();
    if (state) {
      remote_ns_view_->SetTextInputState(state->type, state->flags);
    }
  }

  // End local display::Screen observation via `in_process_ns_view_bridge_`;
  // the remote NSWindow's display::Screen information will be sent by Mojo.
  // TODO(crbug.com/40179941): Maybe just destroy `in_process_ns_view_bridge_`?
  display::Screen::Get()->RemoveObserver(in_process_ns_view_bridge_.get());

  // Popup windows will specify an invalid |parent_ns_view_id|, because popups
  // have their own NSWindows (of which they are the content NSView).
  if (parent_ns_view_id != remote_cocoa::kInvalidNSViewId)
    remote_ns_view_->SetParentWebContentsNSView(parent_ns_view_id);
}

void RenderWidgetHostViewMac::SetParentUiLayer(ui::Layer* parent_ui_layer) {
  if (parent_ui_layer) {
    // The first time that we display using a parent ui::Layer, permanently
    // switch from drawing using Cocoa to only drawing using ui::Views. Erase
    // the existing content being drawn by Cocoa (which may have been set due
    // to races, e.g, in https://crbug.com/845807). Note that this transition
    // must be done lazily because not all code has been updated to use
    // ui::Views (e.g, content_shell). Also note that this call must be done
    // every time the RenderWidgetHostNSViewBridge that `ns_view` points to
    // changes (e.g, due to MigrateNSViewBridge), see
    // https://crbug.com/1222976#c49.
    ns_view_->DisableDisplay();
  }
  if (browser_compositor_)
    browser_compositor_->SetParentUiLayer(parent_ui_layer);
}

void RenderWidgetHostViewMac::SetParentAccessibilityElement(
    id parent_accessibility_element) {
  parent_ax_tree_id_ = ui::AXTreeIDUnknown();
  if (parent_accessibility_element) {
    ui::AXPlatformNode* parent = ui::AXPlatformNode::FromNativeViewAccessible(
        gfx::NativeViewAccessible(parent_accessibility_element));
    if (parent && !parent->IsDestroyed() && parent->GetDelegate()) {
      parent_ax_tree_id_ = parent->GetDelegate()->GetTreeData().tree_id;
    }
  }

  [GetInProcessNSView()
      setAccessibilityParentElement:parent_accessibility_element];
}

RenderWidgetHostViewCocoa* RenderWidgetHostViewMac::GetInProcessNSView() const {
  if (in_process_ns_view_bridge_)
    return in_process_ns_view_bridge_->GetNSView();
  return nullptr;
}

void RenderWidgetHostViewMac::SetDelegate(
    NSObject<RenderWidgetHostViewMacDelegate>* delegate) {
  [GetInProcessNSView() setResponderDelegate:delegate];
}

ui::TextInputType RenderWidgetHostViewMac::GetTextInputType() {
  if (!GetActiveWidget())
    return ui::TEXT_INPUT_TYPE_NONE;
  return text_input_manager_->GetTextInputState()->type;
}

RenderWidgetHostImpl* RenderWidgetHostViewMac::GetActiveWidget() {
  return text_input_manager_ ? text_input_manager_->GetActiveWidget() : nullptr;
}

const TextInputManager::CompositionRangeInfo*
RenderWidgetHostViewMac::GetCompositionRangeInfo() {
  return text_input_manager_ ? text_input_manager_->GetCompositionRangeInfo()
                             : nullptr;
}

const TextInputManager::TextSelection*
RenderWidgetHostViewMac::GetTextSelection() {
  return text_input_manager_ ? text_input_manager_->GetTextSelection(
                                   GetFocusedViewForTextSelection())
                             : nullptr;
}

///////////////////////////////////////////////////////////////////////////////
// RenderWidgetHostViewMac, RenderWidgetHostView implementation:

void RenderWidgetHostViewMac::InitAsChild(gfx::NativeView parent_view) {
  CHECK_EQ(widget_type_, WidgetType::kFrame, base::NotFatalUntil::M152);
}

ui::Compositor* RenderWidgetHostViewMac::GetCompositor() {
  return browser_compositor_ ? browser_compositor_->GetCompositor() : nullptr;
}

void RenderWidgetHostViewMac::InitAsPopup(
    RenderWidgetHostView* parent_host_view,
    const gfx::Rect& pos,
    const gfx::Rect& anchor_rect) {
  CHECK_EQ(widget_type_, WidgetType::kPopup, base::NotFatalUntil::M152);
  // A popup cannot be parented by a child frame view. Its parent must be the
  // top-level outer view (RenderWidgetHostViewMac). Match the Aura
  // implementation and refuse to proceed if the parent is a child frame.
  CHECK(!static_cast<RenderWidgetHostViewBase*>(parent_host_view)
             ->IsRenderWidgetHostViewChildFrame());

  popup_parent_host_view_ =
      static_cast<RenderWidgetHostViewMac*>(parent_host_view);

  RenderWidgetHostViewMac* old_child =
      popup_parent_host_view_->popup_child_host_view_;
  if (old_child) {
    CHECK(old_child->popup_parent_host_view_ == popup_parent_host_view_,
          base::NotFatalUntil::M152);
    old_child->popup_parent_host_view_ = nullptr;
  }
  popup_parent_host_view_->popup_child_host_view_ = this;

  // Use transparent background color for the popup in order to avoid flashing
  // the white background on popup open when dark color-scheme is used.
  SetContentBackgroundColor(SK_ColorTRANSPARENT);

  // If HiDPI capture mode is active for the parent, propagate the scale
  // override to the popup window also. Its content was created assuming
  // that the new window will share the parent window's scale. See
  // https://crbug.com/1354703 .
  scale_override_for_capture_ =
      popup_parent_host_view_->GetScaleOverrideForCapture();

  // This path is used by the time/date picker.
  ns_view_->InitAsPopup(pos, popup_parent_host_view_->ns_view_id_);
  ShowWithVisibility(PageVisibilityState::kVisible);
}

RenderWidgetHostViewBase*
RenderWidgetHostViewMac::GetFocusedViewForTextSelection() {
  // We obtain the TextSelection from focused RWH which is obtained from the
  // frame tree.
  return GetFocusedWidget() ? GetFocusedWidget()->GetView() : nullptr;
}

RenderWidgetHostDelegate*
RenderWidgetHostViewMac::GetFocusedRenderWidgetHostDelegate() {
  if (auto* focused_widget = GetFocusedWidget())
    return focused_widget->delegate();
  return host()->delegate();
}

RenderWidgetHostImpl* RenderWidgetHostViewMac::GetWidgetForKeyboardEvent() {
  // TODO(crbug.com/534500557): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(in_keyboard_event_);
  return RenderWidgetHostImpl::FromID(keyboard_event_widget_process_id_,
                                      keyboard_event_widget_routing_id_);
}

RenderWidgetHostImpl* RenderWidgetHostViewMac::GetWidgetForIme() {
  if (in_keyboard_event_)
    return GetWidgetForKeyboardEvent();
  return GetActiveWidget();
}

void RenderWidgetHostViewMac::ShowWithVisibility(
    PageVisibilityState page_visibility) {
  is_visible_ = true;
  ns_view_->SetVisible(is_visible_);
  browser_compositor_->SetViewVisible(is_visible_);
  OnShowWithPageVisibility(page_visibility);
}

void RenderWidgetHostViewMac::Hide() {
  is_visible_ = false;
  ns_view_->SetVisible(is_visible_);
  browser_compositor_->SetViewVisible(is_visible_);
  auto weak_this = weak_factory_.GetWeakPtr();
  WasOccluded();
  if (!weak_this) {
    return;
  }

  if (base::FeatureList::IsEnabled(::features::kHideDelegatedFrameHostMac)) {
    browser_compositor_->GetDelegatedFrameHost()->WasHidden(
        DelegatedFrameHost::HiddenCause::kOther);
  }
}

void RenderWidgetHostViewMac::NotifyHostAndDelegateOnWasShown(
    std::optional<blink::RecordContentToVisibleTimeRequest>
        tab_switch_start_state) {
  CHECK(host()->IsHidden(), base::NotFatalUntil::M152);

  // SetRenderWidgetHostIsHidden may cause a state transition that switches to
  // a new instance of DelegatedFrameHost and calls WasShown without a
  // RecordContentToVisibleTimeRequest. So if there's a saved frame (meaning the
  // tab switch measurement should go through DelegatedFrameHost) it's important
  // to call RequestSuccessfulPresentationTimeForNextFrame to register the
  // request before the compositor has a chance to commit.
  const bool has_saved_frame =
      browser_compositor_->GetDelegatedFrameHost()->HasSavedFrame();

  browser_compositor_->SetRenderWidgetHostIsHidden(false);

  // If the frame for the renderer is already available, then the
  // tab-switching time is the presentation time for the browser-compositor.
  // SetRenderWidgetHostIsHidden above will show the DelegatedFrameHost
  // in this state, but doesn't include the presentation time request.
  if (tab_switch_start_state) {
    SendVisibleTimeRequestToDelegatedFrameHost(
        *tab_switch_start_state, browser_compositor_->GetDelegatedFrameHost(),
        has_saved_frame);
  }

  host()->WasShown(std::move(tab_switch_start_state));
}

void RenderWidgetHostViewMac::
    RequestSuccessfulPresentationTimeFromHostOrDelegate(
        blink::RecordContentToVisibleTimeRequest visible_time_request) {
  CHECK(!host()->IsHidden(), base::NotFatalUntil::M152);

  // If the frame for the renderer is already available, then the tab-switching
  // time is the presentation time for the browser-compositor.
  SendVisibleTimeRequestToDelegatedFrameHost(
      visible_time_request, browser_compositor_->GetDelegatedFrameHost(),
      browser_compositor_->GetDelegatedFrameHost()->HasSavedFrame());

  if (!visible_time_request.events.empty()) {
    host()->RequestSuccessfulPresentationTimeForNextFrame(
        std::move(visible_time_request));
  }
}

void RenderWidgetHostViewMac::
    CancelSuccessfulPresentationTimeRequestForHostAndDelegate() {
  CHECK(!host()->IsHidden(), base::NotFatalUntil::M152);
  host()->CancelSuccessfulPresentationTimeRequest();
  browser_compositor_->GetDelegatedFrameHost()
      ->CancelSuccessfulPresentationTimeRequest();
}

void RenderWidgetHostViewMac::WasOccluded() {
  if (host()->IsHidden()) {
    return;
  }

  auto weak_this = weak_factory_.GetWeakPtr();
  host()->WasHidden();
  if (!weak_this) {
    return;
  }
  browser_compositor_->SetRenderWidgetHostIsHidden(true);

  // Headless mode forces focus change propagation inside Focus(), since there
  // is no NSWindow to deliver the normal focus change notifications. As a
  // result, when view is hidden, we must explicitly clear its focus state to
  // keep focus behavior consistent and avoid leaving the view marked as focused
  // wrongly.
  if (IsHeadless() && HasFocus()) {
    OnFirstResponderChanged(/*is_first_responder=*/false);
  }
}

void RenderWidgetHostViewMac::SetSize(const gfx::Size& size) {
  gfx::Rect rect = GetViewBounds();
  rect.set_size(size);
  SetBounds(rect);
}

void RenderWidgetHostViewMac::SetBounds(const gfx::Rect& rect) {
  ns_view_->SetBounds(rect);

  // Check if running with no associated NSWindow and force bounds change
  // propagation. This occurs while running headless and causes problems with
  // RenderDocument. See more details here: http://crbug.com/444226873.
  if (IsHeadless()) {
    OnWindowFrameInScreenChanged(rect);
  }
}

gfx::NativeView RenderWidgetHostViewMac::GetNativeView() {
  return gfx::NativeView(GetInProcessNSView());
}

gfx::NativeViewAccessible RenderWidgetHostViewMac::GetNativeViewAccessible() {
  return gfx::NativeViewAccessible(GetInProcessNSView());
}

void RenderWidgetHostViewMac::Focus() {
  // Ignore redundant calls, as they can cause unending loops of focus-setting.
  // crbug.com/998123, crbug.com/804184.
  if (is_first_responder_ || is_getting_focus_)
    return;

  base::AutoReset<bool> is_getting_focus_bit(&is_getting_focus_, true);
  ns_view_->MakeFirstResponder();

  // Check if running with no associated NSWindow and force focus change
  // propagation. This occurs while running headless and causes problems with
  // RenderDocument. See more details here: http://crbug.com/444244102.
  // Here notification callback is invoked asynchronously because focus and
  // activation notifications are nested so synchronous invocation does not
  // always result in the correct state.
  if (IsHeadless()) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&RenderWidgetHostViewMac::OnFirstResponderChanged,
                       weak_factory_.GetWeakPtr(),
                       /*is_first_responder=*/true));
  }
}

bool RenderWidgetHostViewMac::HasFocus() {
  if (has_focus_for_testing_.has_value()) {
    return *has_focus_for_testing_;
  }
  if (base::FeatureList::IsEnabled(
          kRWHVMacHasFocusReturnsFalseForNonKeyWindow)) {
    // In headless mode the NSView is not in a NSWindow.
    return is_first_responder_ && (IsHeadless() || is_window_key_);
  }

  return is_first_responder_;
}

bool RenderWidgetHostViewMac::IsSurfaceAvailableForCopy() {
  return browser_compositor_->GetDelegatedFrameHost()
      ->CanCopyFromCompositingSurface();
}

bool RenderWidgetHostViewMac::IsShowing() {
  return is_visible_;
}

gfx::Rect RenderWidgetHostViewMac::GetViewBounds() {
  return view_bounds_in_window_dip_ +
         window_frame_in_screen_dip_.OffsetFromOrigin();
}

bool RenderWidgetHostViewMac::IsPointerLocked() {
  return pointer_locked_;
}

void RenderWidgetHostViewMac::UpdateCursor(const ui::Cursor& cursor) {
  GetCursorManager()->UpdateCursor(this, cursor);
}

void RenderWidgetHostViewMac::DisplayCursor(const ui::Cursor& cursor) {
  last_displayed_cursor_ = cursor;
  ns_view_->DisplayCursor(cursor);
  // The surface window shows the cursor itself while the pointer is over it;
  // see UnboundedSurfaceWindowMac::DisplayCursor().
  if (auto* window = unbounded_surface_controller().GetWindow()) {
    window->DisplayCursor(cursor);
  }
}

input::CursorManager* RenderWidgetHostViewMac::GetCursorManager() {
  return cursor_manager_.get();
}

void RenderWidgetHostViewMac::OnOldViewDidNavigatePreCommit() {
  CHECK(browser_compositor_) << "Shouldn't be called during destruction!";
  browser_compositor_->DidNavigateMainFramePreCommit();
  ResetGestureDetection();
}

void RenderWidgetHostViewMac::OnNewViewDidNavigatePostCommit() {
  ResetGestureDetection();
}

void RenderWidgetHostViewMac::ResetGestureDetection() {
  if (!features::IsMacDirectTouchEventsEnabled()) {
    gesture_provider_->ResetDetection();
    return;
  }

  // Send the touchcancel from here; one from an out-of-process NSView would
  // arrive too late.
  ScopedInputDispatchPin pin(this);
  if (gesture_provider_->GetCurrentDownEvent()) {
    std::unique_ptr<ui::MotionEvent> cancel_event =
        gesture_provider_->GetLastEventWithoutHistory()->Cancel();
    RouteOrProcessTouchEvent(ui::CreateWebTouchEventFromMotionEvent(
        *cancel_event, /*may_cause_scrolling=*/false, /*hovering=*/false));
  } else {
    gesture_provider_->ResetDetection();
  }

  if (!destroy_pending()) {
    // For an out-of-process view, this cancellation is sent over IPC. If that
    // view receives a new touch before it processes the cancellation, the new
    // touch is cancelled as well.
    ns_view_->CancelActiveDirectTouches();
  }
}

void RenderWidgetHostViewMac::DidEnterBackForwardCache() {
  CHECK(browser_compositor_) << "Shouldn't be called during destruction!";
  SetTextInputActive(false);
  browser_compositor_->DidEnterBackForwardCache();
  // If we have the fallback content timer running, force it to stop. Else, when
  // the page is restored the timer could also fire, setting whatever
  // `DelegatedFrameHost::first_local_surface_id_after_navigation_` as the
  // fallback to our Surfacelayer.
  //
  // This is safe for BFCache restore because we will supply specific fallback
  // surfaces for BFCache.
  //
  // We do not want to call this in `RWHImpl::WasHidden()` because in the case
  // of `Visibility::OCCLUDED` we still want to keep the timer running.
  //
  // Called after to prevent prematurely evict the BFCached surface.
  host()->ForceFirstFrameAfterNavigationTimeout();
  mouse_wheel_phase_handler_.DidEnterBackForwardCache();
}

void RenderWidgetHostViewMac::ActivatedOrEvictedFromBackForwardCache() {
  browser_compositor_->ActivatedOrEvictedFromBackForwardCache();
}

void RenderWidgetHostViewMac::SetIsLoading(bool is_loading) {
  is_loading_ = is_loading;
  // If we ever decide to show the waiting cursor while the page is loading
  // like Chrome does on Windows, call |UpdateCursor()| here.
}

void RenderWidgetHostViewMac::OnUpdateTextInputStateCalled(
    TextInputManager* text_input_manager,
    RenderWidgetHostViewBase* updated_view,
    bool did_update_state) {
  if (!did_update_state)
    return;

  const ui::mojom::TextInputState* state =
      text_input_manager->GetTextInputState();
  if (state)
    ns_view_->SetTextInputState(state->type, state->flags);
  else
    ns_view_->SetTextInputState(ui::TEXT_INPUT_TYPE_NONE, 0);

  // |updated_view| is the last view to change its TextInputState which can be
  // used to start/stop monitoring composition info when it has a focused
  // editable text input field.
  RenderWidgetHostImpl* widget_host =
      RenderWidgetHostImpl::From(updated_view->GetRenderWidgetHost());

  // We might end up here when |updated_view| has had active TextInputState and
  // then got destroyed. In that case, |updated_view->GetRenderWidgetHost()|
  // returns nullptr.
  if (!widget_host)
    return;

  // Set the monitor state based on the text input focus state.
  const bool has_focus = HasFocus();
  const bool is_active_view =
      text_input_manager->GetActiveWidget() &&
      text_input_manager->GetActiveWidget()->GetView() == updated_view;
  bool need_monitor_composition = has_focus && is_active_view && state &&
                                  state->type != ui::TEXT_INPUT_TYPE_NONE;

  widget_host->RequestCompositionUpdates(false /* immediate_request */,
                                         need_monitor_composition);

  if (has_focus && is_active_view) {
    SetTextInputActive(true);

    // Let AppKit cache the new input context to make IMEs happy.
    // See http://crbug.com/73039.
    if (base::FeatureList::IsEnabled(
            kDelayUpdateWindowsAfterTextInputStateChanged)) {
      update_windows_timer_.Start(FROM_HERE, base::Milliseconds(100), this,
                                  &RenderWidgetHostViewMac::UpdateWindowsNow);
    } else {
      [NSApp updateWindows];
    }
  }
}

void RenderWidgetHostViewMac::OnImeCancelComposition(
    TextInputManager* text_input_manager,
    RenderWidgetHostViewBase* updated_view) {
  ns_view_->CancelComposition();
}

void RenderWidgetHostViewMac::OnImeCompositionRangeChanged(
    TextInputManager* text_input_manager,
    RenderWidgetHostViewBase* updated_view,
    bool character_bounds_changed) {
  const TextInputManager::CompositionRangeInfo* info =
      GetCompositionRangeInfo();
  if (!info)
    return;
  // The RangeChanged message is only sent with valid values. The current
  // caret position (start == end) will be sent if there is no IME range.
  ns_view_->SetCompositionRangeInfo(info->range);
}

void RenderWidgetHostViewMac::OnSelectionBoundsChanged(
    TextInputManager* text_input_manager,
    RenderWidgetHostViewBase* updated_view) {
  CHECK_EQ(GetTextInputManager(), text_input_manager,
           base::NotFatalUntil::M152);

  // The rest of the code is to support the Mac Zoom feature tracking the
  // text caret; we can skip it if that feature is not currently enabled.
  if (!UAZoomEnabled())
    return;

  RenderWidgetHostViewBase* focused_view = GetFocusedViewForTextSelection();
  if (!focused_view)
    return;

  const TextInputManager::SelectionRegion* region =
      GetTextInputManager()->GetSelectionRegion(focused_view);
  if (!region)
    return;

  // Create a rectangle for the edge of the selection focus, which will be
  // the same as the caret position if the selection is collapsed. That's
  // what we want to try to keep centered on-screen if possible.
  gfx::Rect gfx_caret_rect(region->focus.edge_start_rounded().x(),
                           region->focus.edge_start_rounded().y(), 1,
                           region->focus.GetHeight());
  gfx_caret_rect += view_bounds_in_window_dip_.OffsetFromOrigin();
  gfx_caret_rect += window_frame_in_screen_dip_.OffsetFromOrigin();

  // Note that UAZoomChangeFocus wants unflipped screen coordinates.
  NSRect caret_rect = gfx_caret_rect.ToCGRect();
  UAZoomChangeFocus(&caret_rect, &caret_rect, kUAZoomFocusTypeInsertionPoint);
}

void RenderWidgetHostViewMac::OnTextSelectionChanged(
    TextInputManager* text_input_manager,
    RenderWidgetHostViewBase* updated_view) {
  CHECK_EQ(GetTextInputManager(), text_input_manager,
           base::NotFatalUntil::M152);

  const TextInputManager::TextSelection* selection = GetTextSelection();
  if (!selection)
    return;

  // Omit masked password text so AppKit and app shims never receive it,
  // while keeping the offset and range intact.
  ns_view_->SetTextSelection(
      selection->is_masked() ? std::u16string() : selection->text(),
      selection->offset(), selection->range());
}

void RenderWidgetHostViewMac::OnGestureEvent(
    const ui::GestureEventData& gesture) {
  if (!host() || destroy_pending()) {
    return;
  }

  const bool direct_touch_enabled = features::IsMacDirectTouchEventsEnabled();
  if (direct_touch_enabled &&
      (gesture.type() == ui::EventType::kGesturePinchBegin ||
       gesture.type() == ui::EventType::kGesturePinchUpdate ||
       gesture.type() == ui::EventType::kGesturePinchEnd) &&
      !host()->IsPinchToZoomEnabled()) {
    return;
  }

  ScopedInputDispatchPin pin(this);
  blink::WebGestureEvent web_gesture =
      ui::CreateWebGestureEventFromGestureEventData(gesture);

  if (direct_touch_enabled) {
    if (gesture.type() == ui::EventType::kGestureScrollBegin) {
      // End any pending wheel scroll first to keep wheel latching correct.
      mouse_wheel_phase_handler_.DispatchPendingWheelEndEvent();
      if (!host() || destroy_pending()) {
        return;
      }
    } else if (gesture.type() == ui::EventType::kGestureScrollEnd ||
               gesture.type() == ui::EventType::kScrollFlingStart) {
      // Wheel events are ignored during a touchscreen scroll, so make sure the
      // next one starts a new wheel scroll.
      mouse_wheel_phase_handler_.IgnorePendingWheelEndEvent();
    }
  }

  ui::LatencyInfo latency_info;

  if (ShouldRouteEvents()) {
    blink::WebGestureEvent gesture_event(web_gesture);
    host()->GetInputEventRouter()->RouteGestureEvent(this, &gesture_event,
                                                     latency_info);
  } else {
    host()->GetRenderInputRouter()->ForwardGestureEventWithLatencyInfo(
        web_gesture, latency_info);
  }
}

void RenderWidgetHostViewMac::OnRenderFrameMetadataChangedAfterActivation(
    base::TimeTicks activation_time) {
  // TODO(crbug.com/40219248): Remove toSkColor and make all SkColor4f.
  last_frame_root_background_color_ = host()
                                          ->render_frame_metadata_provider()
                                          ->LastRenderFrameMetadata()
                                          .root_background_color.toSkColor();
}

void RenderWidgetHostViewMac::RenderProcessGone() {
  DestroyOrDefer();
}

void RenderWidgetHostViewMac::CleanUpHostObservers() {
  if (host()) {
    host()->render_frame_metadata_provider()->RemoveObserver(this);
    host()->ViewDestroyed();
  }
}

void RenderWidgetHostViewMac::DestroyImpl() {
  browser_compositor_.reset();
  delete this;
}

void RenderWidgetHostViewMac::OnDestroyOrDefer() {
  ShutdownAndDisconnect();
}

void RenderWidgetHostViewMac::ShutdownAndDisconnect() {
  if (disconnected_) {
    return;
  }
  disconnected_ = true;

  weak_factory_.InvalidateWeakPtrs();

  if (text_input_manager_) {
    text_input_manager_->RemoveObserver(this);
  }

  gesture_provider_->Shutdown();

  if (popup_parent_host_view_) {
    CHECK(!popup_parent_host_view_->popup_child_host_view_ ||
              popup_parent_host_view_->popup_child_host_view_ == this,
          base::NotFatalUntil::M152);
    popup_parent_host_view_->popup_child_host_view_ = nullptr;
  }
  if (popup_child_host_view_) {
    CHECK(!popup_child_host_view_->popup_parent_host_view_ ||
              popup_child_host_view_->popup_parent_host_view_ == this,
          base::NotFatalUntil::M152);
    popup_child_host_view_->popup_parent_host_view_ = nullptr;
  }

  [CursorAccessibilityScaleFactorNotifier.sharedNotifier
      removeObserver:cursor_scale_observer_];

  UnlockKeyboard();

  // Unlock the mouse in the NSView's process before destroying our bridge to
  // it.
  if (pointer_locked_) {
    pointer_locked_ = false;
    if (ns_view_) {
      ns_view_->SetCursorLocked(false);
    }
  }

  // Destroy the local and remote bridges to the NSView.
  if (cursor_manager_) {
    cursor_manager_->ViewBeingDestroyed(this);
  }
  ns_view_ = nullptr;
  in_process_ns_view_bridge_.reset();
  remote_ns_view_client_receiver_.reset();
  if (remote_ns_view_) {
    remote_ns_view_->Destroy();
  }
  remote_ns_view_.reset();

  mouse_wheel_phase_handler_.IgnorePendingWheelEndEvent();
}

void RenderWidgetHostViewMac::UpdateTooltipUnderCursor(
    const std::u16string& tooltip_text) {
  if (GetCursorManager()->IsViewUnderCursor(this))
    UpdateTooltip(tooltip_text);
}

void RenderWidgetHostViewMac::UpdateTooltip(
    const std::u16string& tooltip_text) {
  SetTooltipText(tooltip_text);
}

void RenderWidgetHostViewMac::UpdateScreenInfo() {
  // Update the size, scale factor, color profile, and any other properties of
  // the NSView or pertinent NSScreens. Propagate these to the
  // RenderWidgetHostImpl as well.

  // During auto-resize it is the responsibility of the caller to ensure that
  // the NSView and RenderWidgetHostImpl are kept in sync.
  if (!host()->auto_resize_enabled()) {
    if (host()->delegate()) {
      host()->delegate()->SendScreenRects();
    } else {
      host()->SendScreenRects();
    }
  }

  // Update with the latest display list from the remote process if needed.
  bool current_display_changed = false;
  bool any_display_changed = false;
  if (new_screen_infos_from_shim_.has_value()) {
    current_display_changed =
        new_screen_infos_from_shim_->current() != screen_infos_.current();
    any_display_changed = new_screen_infos_from_shim_.value() != screen_infos_;

    screen_infos_ = new_screen_infos_from_shim_.value();
    original_screen_infos_ = screen_infos_;
    new_screen_infos_from_shim_.reset();
  }

  std::pair<bool, bool> was_updated = MaybeUpdateScreenInfosForHiDPI();
  any_display_changed |= was_updated.first;
  current_display_changed |= was_updated.second;

  bool dip_size_changed = view_bounds_in_window_dip_.size() !=
                          browser_compositor_->GetRendererSize();

  if (dip_size_changed || current_display_changed) {
    browser_compositor_->UpdateSurfaceFromNSView(
        view_bounds_in_window_dip_.size());
  }

  // TODO(crbug.com/40165361): Unify display info caching and change detection.
  // Notify the associated RenderWidgetHostImpl when screen info has changed.
  // That will synchronize visual properties needed for frame tree rendering
  // and for web platform APIs that expose screen and window info and events.
  // RenderWidgetHostImpl will query BrowserCompositorMac for the dimensions
  // to send to the renderer, so BrowserCompositorMac must be updated first.
  if (dip_size_changed || any_display_changed) {
    host()->NotifyScreenInfoChanged(
        /*ignore_ack=*/any_display_changed ||
        !base::FeatureList::IsEnabled(kThrottleResizeIpc));
  }
}

viz::ScopedSurfaceIdAllocator
RenderWidgetHostViewMac::DidUpdateVisualProperties(
    const cc::RenderFrameMetadata& metadata) {
  base::OnceCallback<void()> allocation_task = base::BindOnce(
      base::IgnoreResult(
          &RenderWidgetHostViewMac::OnDidUpdateVisualPropertiesComplete),
      weak_factory_.GetWeakPtr(), metadata);
  return browser_compositor_->GetScopedRendererSurfaceIdAllocator(
      std::move(allocation_task));
}

void RenderWidgetHostViewMac::DidNavigate() {
  browser_compositor_->DidNavigate();
}

gfx::Size RenderWidgetHostViewMac::GetRequestedRendererSize() {
  return browser_compositor_->GetRendererSize();
}

namespace {

// A helper function for CombineTextNodesAndMakeCallback() below. It would
// ordinarily be a helper lambda in that class method, but it processes a tree
// and needs to be recursive, and that's crazy difficult to do with a lambda.
// TODO(avi): Move this to be a lambda when P0839R0 lands in C++.
void AddTextNodesToVector(const ui::AXNode* node,
                          std::vector<std::u16string>* strings) {
  if (node->GetRole() == ax::mojom::Role::kStaticText) {
    if (node->HasStringAttribute(ax::mojom::StringAttribute::kName)) {
      std::u16string value =
          node->GetString16Attribute(ax::mojom::StringAttribute::kName);
      strings->emplace_back(value);
    }
    return;
  }

  for (auto iter = node->UnignoredChildrenBegin();
       iter != node->UnignoredChildrenEnd(); ++iter) {
    AddTextNodesToVector(iter.get(), strings);
  }
}

using SpeechCallback = base::OnceCallback<void(std::u16string_view)>;
void CombineTextNodesAndMakeCallback(SpeechCallback callback,
                                     ui::AXTreeUpdate& update) {
  std::vector<std::u16string> text_node_contents;
  text_node_contents.reserve(update.nodes.size());

  ui::AXTree tree(update);

  AddTextNodesToVector(tree.root(), &text_node_contents);

  std::move(callback).Run(base::JoinString(text_node_contents, u"\n"));
}

}  // namespace

void RenderWidgetHostViewMac::GetPageTextForSpeech(SpeechCallback callback) {
  // Note that we are calling WebContents::RequestAXTreeSnapshot() with a limit
  // of 5000 nodes returned. For large pages, this call might hit that limit
  // (and in practice it may return slightly more than 5000 to ensure a
  // well-formed tree).
  //
  // This is a reasonable limit. The "Start Speaking" call dates back to the
  // earliest days of the Mac, before accessibility. It was designed to show off
  // the speech capabilities of the Mac, which is fine, but is mostly
  // inapplicable nowadays. Is it useful to have the Mac read megabytes of text
  // with zero control over positioning, with no fast-forward or rewind? What
  // does it even mean to read a Web 2.0 dynamic, AJAXy page aloud from
  // beginning to end?
  //
  // If this is an issue, please file a bug explaining the situation and how the
  // limits of this feature affect you in the real world.

  GetWebContents()->RequestAXTreeSnapshot(
      base::BindOnce(CombineTextNodesAndMakeCallback, std::move(callback)),
      ui::AXMode::kWebContents,
      /* max_nodes= */ 5000,
      /* timeout= */ {}, WebContents::AXTreeSnapshotPolicy::kAll);
}

void RenderWidgetHostViewMac::SpeakSelection() {
  const TextInputManager::TextSelection* selection = GetTextSelection();
  if (selection && !selection->selected_text().empty()) {
    if (!selection->is_masked()) {
      ui::TextServicesContextMenu::SpeakText(selection->selected_text());
    }
    return;
  }

  // With no selection, speak an approximation of the entire contents of the
  // page.
  GetPageTextForSpeech(base::BindOnce(ui::TextServicesContextMenu::SpeakText));
}

void RenderWidgetHostViewMac::SetWindowFrameInScreen(const gfx::Rect& rect) {
  DCHECK(IsHeadless())
      << "This method should only be called in headless browser!";
  OnWindowFrameInScreenChanged(rect);

  // Force screen info update because with no NSWindow in headless there is no
  // notification to trigger it automatically. This ensures correct current
  // screen association. Note the use of the generic variant of
  // UpdateScreenInfo() that does not consider Cocoa provided screen info.
  RenderWidgetHostViewBase::UpdateScreenInfo();
}

void RenderWidgetHostViewMac::SetForceSpecifiedDeadline(
    std::optional<uint32_t> deadline_in_frames) {
  if (browser_compositor_) {
    if (auto* dfh = browser_compositor_->GetDelegatedFrameHost()) {
      dfh->SetForceSpecifiedDeadline(deadline_in_frames);
    }
  }
}

std::optional<uint32_t>
RenderWidgetHostViewMac::GetForceSpecifiedDeadlineForTesting() {
  if (browser_compositor_) {
    if (auto* dfh = browser_compositor_->GetDelegatedFrameHost()) {
      return dfh->GetForceSpecifiedDeadlineForTesting();
    }
  }
  return std::nullopt;
}

//
// RenderWidgetHostViewCocoa uses the stored selection text,
// which implements NSServicesRequests protocol.
//

void RenderWidgetHostViewMac::SetShowingContextMenu(bool showing) {
  ns_view_->SetShowingContextMenu(showing);
}

void RenderWidgetHostViewMac::SetSupportsAutoFill(bool supports) {
  ns_view_->SetSupportsAutoFill(supports);
}

void RenderWidgetHostViewMac::CopyFromSurfaceImpl(
    const gfx::Rect& src_subrect,
    const gfx::Size& dst_size,
    bool is_copy_request_secure,
    base::TimeDelta timeout,
    base::OnceCallback<void(const content::CopyFromSurfaceResult&)> callback) {
  base::WeakPtr<RenderWidgetHostImpl> popup_host;
  base::WeakPtr<DelegatedFrameHost> popup_frame_host;
  if (popup_child_host_view_) {
    popup_host = popup_child_host_view_->host()->GetWeakPtr();
    popup_frame_host = popup_child_host_view_->BrowserCompositor()
                           ->GetDelegatedFrameHost()
                           ->GetWeakPtr();
  }
  // TODO(crbug.com/40743791): Resolve potential differences between display
  // info caches in RenderWidgetHostViewMac and BrowserCompositorMac.
  RenderWidgetHostViewBase::CopyMainAndPopupFromSurface(
      host()->GetWeakPtr(),
      browser_compositor_->GetDelegatedFrameHost()->GetWeakPtr(), popup_host,
      popup_frame_host, src_subrect, dst_size, GetDeviceScaleFactor(),
      is_copy_request_secure, timeout, std::move(callback));
}

ui::FilteredGestureProvider*
RenderWidgetHostViewMac::GetFilteredGestureProviderForTesting() {
  return gesture_provider_.get();
}

void RenderWidgetHostViewMac::OnDidUpdateVisualPropertiesComplete(
    const cc::RenderFrameMetadata& metadata) {
  browser_compositor_->UpdateSurfaceFromChild(
      host()->auto_resize_enabled(), metadata.device_scale_factor,
      metadata.viewport_size_in_pixels,
      metadata.local_surface_id.value_or(viz::LocalSurfaceId()));
}

void RenderWidgetHostViewMac::TakeFallbackContentFrom(
    RenderWidgetHostView* view) {
  CHECK(!static_cast<RenderWidgetHostViewBase*>(view)
             ->IsRenderWidgetHostViewChildFrame(),
        base::NotFatalUntil::M152);
  RenderWidgetHostViewMac* view_mac =
      static_cast<RenderWidgetHostViewMac*>(view);
  ScopedCAActionDisabler disabler;
  CopyBackgroundColorIfPresentFrom(*view);

  // Make the NSView for |this| display the same content as is being displayed
  // in the NSView for |view_mac|.
  const gfx::CALayerParams* ca_layer_params =
      view_mac->browser_compositor_->GetLastCALayerParams();
  if (ca_layer_params)
    ns_view_->SetCALayerParams(ca_layer_params->CloneWithoutFence());
  browser_compositor_->TakeFallbackContentFrom(
      view_mac->browser_compositor_.get());
}

bool RenderWidgetHostViewMac::IsHTMLFormPopup() const {
  return !!popup_parent_host_view_;
}

uint64_t RenderWidgetHostViewMac::GetNSViewId() const {
  return ns_view_id_;
}

void RenderWidgetHostViewMac::SetShouldUseDefaultDeadlineOnResize(bool enable) {
  use_default_deadline_on_resize_ = enable;
}

bool RenderWidgetHostViewMac::GetLineBreakIndex(
    const std::vector<gfx::Rect>& bounds,
    const gfx::Range& range,
    size_t* line_break_point) {
  CHECK(line_break_point, base::NotFatalUntil::M152);
  if (range.start() >= bounds.size() || range.is_reversed() || range.is_empty())
    return false;

  // We can't check line breaking completely from only rectangle array. Thus we
  // assume the line breaking as the next character's y offset is larger than
  // a threshold. Currently the threshold is determined as minimum y offset plus
  // 75% of maximum height.
  // TODO(nona): Check the threshold is reliable or not.
  // TODO(nona): Bidi support.
  const size_t loop_end_idx =
      std::min(bounds.size(), static_cast<size_t>(range.end()));
  int max_height = 0;
  int min_y_offset = std::numeric_limits<int32_t>::max();
  for (size_t idx = range.start(); idx < loop_end_idx; ++idx) {
    max_height = std::max(max_height, bounds[idx].height());
    min_y_offset = std::min(min_y_offset, bounds[idx].y());
  }
  int line_break_threshold = min_y_offset + (max_height * 3 / 4);
  for (size_t idx = range.start(); idx < loop_end_idx; ++idx) {
    if (bounds[idx].y() > line_break_threshold) {
      *line_break_point = idx;
      return true;
    }
  }
  return false;
}

gfx::Rect RenderWidgetHostViewMac::GetFirstRectForCompositionRange(
    const gfx::Range& range,
    gfx::Range* actual_range) {
  TRACE_EVENT1("ime",
               "RenderWidgetHostViewMac::GetFirstRectForCompositionRange",
               "range", range.ToString());

  const TextInputManager::CompositionRangeInfo* composition_info =
      GetCompositionRangeInfo();
  if (!composition_info)
    return gfx::Rect();

  CHECK(actual_range, base::NotFatalUntil::M152);
  CHECK(!composition_info->character_bounds.empty(), base::NotFatalUntil::M152);
  CHECK(range.start() <= composition_info->character_bounds.size(),
        base::NotFatalUntil::M152);
  CHECK(range.end() <= composition_info->character_bounds.size(),
        base::NotFatalUntil::M152);

  if (range.is_empty()) {
    *actual_range = range;
    if (range.start() == composition_info->character_bounds.size()) {
      return gfx::Rect(
          composition_info->character_bounds[range.start() - 1].right(),
          composition_info->character_bounds[range.start() - 1].y(), 0,
          composition_info->character_bounds[range.start() - 1].height());
    } else {
      return gfx::Rect(
          composition_info->character_bounds[range.start()].x(),
          composition_info->character_bounds[range.start()].y(), 0,
          composition_info->character_bounds[range.start()].height());
    }
  }

  size_t end_idx;
  if (!GetLineBreakIndex(composition_info->character_bounds, range, &end_idx)) {
    end_idx = range.end();
  }
  *actual_range = gfx::Range(range.start(), end_idx);
  gfx::Rect rect = composition_info->character_bounds[range.start()];
  for (size_t i = range.start() + 1; i < end_idx; ++i) {
    rect.Union(composition_info->character_bounds[i]);
  }
  return rect;
}

gfx::Range RenderWidgetHostViewMac::ConvertCharacterRangeToCompositionRange(
    const gfx::Range& request_range,
    const TextInputManager::CompositionRangeInfo* composition_info) {
  if (!composition_info)
    return gfx::Range::InvalidRange();

  if (composition_info->range.is_empty())
    return gfx::Range::InvalidRange();

  if (composition_info->range.is_reversed())
    return gfx::Range::InvalidRange();

  if (request_range.start() < composition_info->range.start())
    return gfx::Range::InvalidRange();

  // Heuristic: truncate the request range within the composition range.
  uint32_t truncated_request_start =
      std::min(request_range.start(), composition_info->range.end());
  uint32_t truncated_request_end =
      std::min(request_range.end(), composition_info->range.end());

  return gfx::Range(truncated_request_start - composition_info->range.start(),
                    truncated_request_end - composition_info->range.start());
}

WebContents* RenderWidgetHostViewMac::GetWebContents() {
  return WebContents::FromRenderViewHost(RenderViewHost::From(host()));
}

RenderWidgetHostViewMac::GetCachedFirstRectResult
RenderWidgetHostViewMac::GetCachedFirstRectForCharacterRange(
    const gfx::Range& requested_range,
    gfx::Rect* rect,
    gfx::Range* actual_range) {
  if (!GetTextInputManager()) {
    return GetCachedFirstRectResult::kNoTextInputManager;
  }

  CHECK(rect, base::NotFatalUntil::M152);
  // This exists to make IMEs more responsive, see http://crbug.com/115920
  TRACE_EVENT1("ime",
               "RenderWidgetHostViewMac::GetCachedFirstRectForCharacterRange",
               "requested range", requested_range.ToString());

  const TextInputManager::TextSelection* selection = GetTextSelection();
  if (!selection) {
    return GetCachedFirstRectResult::kNoTextSelection;
  }

  // If requested range is right after caret, we can just return it.
  if (selection->range().is_empty() &&
      requested_range.start() == selection->range().end()) {
    CHECK(GetFocusedWidget(), base::NotFatalUntil::M152);
    if (actual_range)
      *actual_range = requested_range;

    // Check selection bounds first (currently populated only for EditContext)
    const std::optional<gfx::Rect> text_selection_bound =
        GetTextInputManager()->GetTextSelectionBounds();
    if (text_selection_bound) {
      *rect = text_selection_bound.value();
      TRACE_EVENT1(
          "ime",
          "RenderWidgetHostViewMac::GetCachedFirstRectForCharacterRange",
          "GetTextSelectionBounds", rect->ToString());
      return GetCachedFirstRectResult::kFound;
    }

    // If no selection bounds, fall back to use selection region.
    *rect = GetTextInputManager()
                ->GetSelectionRegion(GetFocusedWidget()->GetView())
                ->caret_rect;
    TRACE_EVENT1(
        "ime", "RenderWidgetHostViewMac::GetCachedFirstRectForCharacterRange",
        "caret_rect", rect->ToString());
    return GetCachedFirstRectResult::kFound;
  }

  const TextInputManager::CompositionRangeInfo* composition_info =
      GetCompositionRangeInfo();
  if (!composition_info || composition_info->range.is_empty()) {
    // Fall back to the selection range if there's no composition range.
    return GetFirstRectFromSelection(requested_range, selection, rect,
                                     actual_range);
  }

  // If firstRectForCharacterRange in WebFrame is failed in renderer,
  // ImeCompositionRangeChanged will be sent with empty vector.
  if (!composition_info || composition_info->character_bounds.empty()) {
    // TODO(crbug.com/449764056): Modify this fallback when/if an async
    // equivalent of NSTextInputClient becomes available. Return
    // kNoCompositionBounds if the caller can make an async query to the
    // renderer, and use the selection rect as a fallback if the caller can only
    // make a sync query.
    return GetFirstRectFromSelection(requested_range, selection, rect,
                                     actual_range);
  }

  const gfx::Range request_range_in_composition =
      ConvertCharacterRangeToCompositionRange(requested_range,
                                              composition_info);
  if (request_range_in_composition == gfx::Range::InvalidRange()) {
    // TODO(crbug.com/449764056): Modify this fallback when/if an async
    // equivalent of NSTextInputClient becomes available. Return
    // kInvalidCompositionRange if the caller can make an async query to the
    // renderer, and use the selection rect as a fallback if the caller can only
    // make a sync query.
    return GetFirstRectFromSelection(requested_range, selection, rect,
                                     actual_range);
  }

  CHECK_EQ(composition_info->character_bounds.size(),
           composition_info->range.length(), base::NotFatalUntil::M152);

  gfx::Range ui_actual_range;
  *rect = GetFirstRectForCompositionRange(request_range_in_composition,
                                          &ui_actual_range);

  TRACE_EVENT1("ime",
               "RenderWidgetHostViewMac::GetCachedFirstRectForCharacterRange",
               "GetFirstRectForCompositionRange", rect->ToString());

  if (actual_range) {
    *actual_range =
        gfx::Range(composition_info->range.start() + ui_actual_range.start(),
                   composition_info->range.start() + ui_actual_range.end());
  }
  return GetCachedFirstRectResult::kFound;
}

RenderWidgetHostViewMac::GetCachedFirstRectResult
RenderWidgetHostViewMac::GetFirstRectFromSelection(
    const gfx::Range& requested_range,
    const TextInputManager::TextSelection* selection,
    gfx::Rect* rect,
    gfx::Range* actual_range) {
  CHECK(selection);
  // TODO(crbug.com/449764056): Remove this feature check when/if an async
  // equivalent of NSTextInputClient becomes available. Instead, check the
  // selection bounds if the caller can make an async query to the renderer, and
  // skip the check (potentially returning an empty result if the selection is
  // invalid) if the caller can only make a sync query.
  if (!base::FeatureList::IsEnabled(
          features::kCachedFirstRectAllowRangeOutsideSelection) &&
      !requested_range.IsBoundedBy(selection->range())) {
    // An invalid range will always fail the IsBoundedBy() check.
    return selection->range().IsValid()
               ? GetCachedFirstRectResult::kNotBoundedBySelection
               : GetCachedFirstRectResult::kInvalidSelection;
  }
  CHECK(GetFocusedWidget(), base::NotFatalUntil::M152);
  if (actual_range) {
    *actual_range = selection->range();
  }
  *rect = GetTextInputManager()
              ->GetSelectionRegion(GetFocusedWidget()->GetView())
              ->first_selection_rect;
  TRACE_EVENT1("ime",
               "RenderWidgetHostViewMac::GetCachedFirstRectForCharacterRange",
               "first_selection_rect", rect->ToString());
  return GetCachedFirstRectResult::kFound;
}

void RenderWidgetHostViewMac::FocusedNodeChanged(
    bool is_editable_node,
    const gfx::Rect& node_bounds_in_screen) {
  ns_view_->CancelComposition();

  // If the Mac Zoom feature is enabled, update it with the bounds of the
  // current focused node so that it can ensure that it's scrolled into view.
  // Don't do anything if it's an editable node, as this will be handled by
  // OnSelectionBoundsChanged instead.
  if (UAZoomEnabled() && !is_editable_node) {
    NSRect bounds = node_bounds_in_screen.ToCGRect();
    UAZoomChangeFocus(&bounds, nullptr, kUAZoomFocusTypeOther);
  }
}

void RenderWidgetHostViewMac::ClearFallbackSurfaceForCommitPending() {
  browser_compositor_->GetDelegatedFrameHost()
      ->ClearFallbackSurfaceForCommitPending();
  browser_compositor_->InvalidateLocalSurfaceIdOnEviction();
}

void RenderWidgetHostViewMac::ResetFallbackToFirstNavigationSurface() {
  browser_compositor_->GetDelegatedFrameHost()
      ->ResetFallbackToFirstNavigationSurface();
}

void RenderWidgetHostViewMac::OnUnconfirmedTapConvertedToTap() {
  gesture_provider_->OnUnconfirmedTapConvertedToTap();
}

bool RenderWidgetHostViewMac::RequestRepaintOnNewSurface() {
  return browser_compositor_->ForceNewSurfaceId();
}

bool RenderWidgetHostViewMac::HasSavedCompositorFrame() const {
  return browser_compositor_ &&
         browser_compositor_->GetDelegatedFrameHost()->HasSavedFrame();
}

void RenderWidgetHostViewMac::SetEvictOnHide(bool evict_on_hide) {
  if (browser_compositor_) {
    browser_compositor_->SetEvictOnHide(evict_on_hide);
  }
}

void RenderWidgetHostViewMac::TransformPointToRootSurface(gfx::PointF* point) {
  browser_compositor_->TransformPointToRootSurface(point);
}

gfx::Rect RenderWidgetHostViewMac::GetBoundsInScreen() {
  return window_frame_in_screen_dip_;
}

blink::mojom::PointerLockResult RenderWidgetHostViewMac::LockPointer(
    bool request_unadjusted_movement) {
  if (pointer_locked_) {
    return blink::mojom::PointerLockResult::kSuccess;
  }

  pointer_locked_ = true;
  pointer_lock_unadjusted_movement_ = request_unadjusted_movement;

  // Lock position of mouse cursor and hide it.
  ns_view_->SetCursorLockedUnacceleratedMovement(request_unadjusted_movement);
  ns_view_->SetCursorLocked(true);

  // Clear the tooltip window.
  SetTooltipText(std::u16string());

  return blink::mojom::PointerLockResult::kSuccess;
}

blink::mojom::PointerLockResult RenderWidgetHostViewMac::ChangePointerLock(
    bool request_unadjusted_movement) {
  pointer_lock_unadjusted_movement_ = request_unadjusted_movement;
  ns_view_->SetCursorLockedUnacceleratedMovement(request_unadjusted_movement);
  return blink::mojom::PointerLockResult::kSuccess;
}

void RenderWidgetHostViewMac::UnlockPointer() {
  if (!pointer_locked_) {
    return;
  }
  pointer_locked_ = false;
  pointer_lock_unadjusted_movement_ = false;
  ns_view_->SetCursorLocked(false);
  ns_view_->SetCursorLockedUnacceleratedMovement(false);

  if (host())
    host()->LostPointerLock();
}

bool RenderWidgetHostViewMac::GetIsPointerLockedUnadjustedMovementForTesting() {
  return pointer_locked_ && pointer_lock_unadjusted_movement_;
}

bool RenderWidgetHostViewMac::CanBePointerLocked() {
  return HasFocus() && is_window_key_;
}

bool RenderWidgetHostViewMac::AccessibilityHasFocus() {
  return HasFocus() && is_window_key_;
}

bool RenderWidgetHostViewMac::LockKeyboard(
    std::optional<base::flat_set<ui::DomCode>> dom_codes) {
  std::optional<std::vector<uint32_t>> uint_dom_codes;
  if (dom_codes) {
    uint_dom_codes.emplace();
    for (const auto& dom_code : *dom_codes)
      uint_dom_codes->push_back(static_cast<uint32_t>(dom_code));
  }
  is_keyboard_locked_ = true;
  ns_view_->LockKeyboard(uint_dom_codes);
  return true;
}

void RenderWidgetHostViewMac::UnlockKeyboard() {
  if (!is_keyboard_locked_)
    return;

  is_keyboard_locked_ = false;
  if (ns_view_) {
    ns_view_->UnlockKeyboard();
  }
}

bool RenderWidgetHostViewMac::IsKeyboardLocked() {
  return is_keyboard_locked_;
}

base::flat_map<std::string, std::string>
RenderWidgetHostViewMac::GetKeyboardLayoutMap() {
  return ui::GenerateDomKeyboardLayoutMap();
}

blink::mojom::InputEventResultState RenderWidgetHostViewMac::FilterInputEvent(
    const blink::WebInputEvent& input_event) {
  // A touchscreen scroll that the responder delegate is handling itself (as a
  // history swipe) shouldn't also scroll the page. kNoConsumerExists, unlike
  // kConsumed, also stops any fling. A remote view's delegate can't be asked.
  if (input_event.GetType() == WebInputEvent::Type::kGestureScrollUpdate &&
      static_cast<const WebGestureEvent&>(input_event).SourceDevice() ==
          blink::WebGestureDevice::kTouchscreen &&
      features::IsMacDirectTouchEventsEnabled() && !remote_ns_view_ &&
      [GetInProcessNSView() responderDelegateIsHandlingTouchscreenScroll]) {
    return blink::mojom::InputEventResultState::kNoConsumerExists;
  }

  return blink::mojom::InputEventResultState::kNotConsumed;
}

void RenderWidgetHostViewMac::GestureEventAck(
    const WebGestureEvent& event,
    blink::mojom::InputEventResultSource ack_source,
    blink::mojom::InputEventResultState ack_result) {
  ForwardTouchpadZoomEventIfNecessary(event, ack_result);

  // Stop flinging if a GSU event with momentum phase is sent to the renderer
  // but not consumed.
  StopFlingingIfNecessary(event, ack_result);

  // Touchscreen scrolls don't affect wheel latching.
  if (event.SourceDevice() != blink::WebGestureDevice::kTouchscreen ||
      !features::IsMacDirectTouchEventsEnabled()) {
    mouse_wheel_phase_handler_.GestureEventAck(event, ack_result);
  }

  bool consumed = ack_result == blink::mojom::InputEventResultState::kConsumed;
  switch (event.GetType()) {
    case WebInputEvent::Type::kGestureScrollBegin:
    case WebInputEvent::Type::kGestureScrollUpdate:
    case WebInputEvent::Type::kGestureScrollEnd: {
      auto input_event = std::make_unique<blink::WebCoalescedInputEvent>(
          event.Clone(), std::vector<std::unique_ptr<blink::WebInputEvent>>{},
          std::vector<std::unique_ptr<blink::WebInputEvent>>{},
          ui::LatencyInfo());
      ns_view_->GestureScrollEventAck(std::move(input_event), consumed);
    }
      return;
    default:
      break;
  }
}

void RenderWidgetHostViewMac::ProcessAckedTouchEvent(
    const input::TouchEventWithLatencyInfo& touch,
    blink::mojom::InputEventResultState ack_result) {
  const bool event_consumed =
      ack_result == blink::mojom::InputEventResultState::kConsumed;
  // OnTouchEventAck() triggers synchronous gesture dispatch, which can lead to
  // focus or window activation changes. Observers of these changes may
  // synchronously destroy the WebContents and this view. Guard with
  // ScopedInputDispatchPin.
  ScopedInputDispatchPin pin(this);
  scoped_refptr<ui::FilteredGestureProvider> protector(gesture_provider_);
  protector->OnTouchEventAck(
      touch.event.unique_touch_event_id, event_consumed,
      input::InputEventResultStateIsSetBlocking(ack_result));
  if (destroy_pending()) {
    return;
  }
  if (touch.event.touch_start_or_first_touch_move && event_consumed && host()) {
    if (auto* router = host()->GetInputEventRouter()) {
      router->OnHandledTouchStartOrFirstTouchMove(
          touch.event.unique_touch_event_id);
    }
  }
}

void RenderWidgetHostViewMac::DidOverscroll(
    const ui::DidOverscrollParams& params) {
  ns_view_->DidOverscroll(blink::mojom::DidOverscrollParams::New(
      params.accumulated_overscroll, params.latest_overscroll_delta,
      params.current_fling_velocity, params.causal_event_viewport_point,
      params.overscroll_behavior, params.source_device));
}

std::unique_ptr<SyntheticGestureTarget>
RenderWidgetHostViewMac::CreateSyntheticGestureTarget() {
  RenderWidgetHostImpl* host =
      RenderWidgetHostImpl::From(GetRenderWidgetHost());
  return std::unique_ptr<SyntheticGestureTarget>(
      new SyntheticGestureTargetMac(host, GetInProcessNSView()));
}

const viz::LocalSurfaceId& RenderWidgetHostViewMac::GetLocalSurfaceId() const {
  return browser_compositor_->GetRendererLocalSurfaceId();
}

void RenderWidgetHostViewMac::InvalidateLocalSurfaceIdAndAllocationGroup() {
  browser_compositor_->InvalidateSurfaceAllocationGroup();
}

void RenderWidgetHostViewMac::UpdateFrameSinkIdRegistration() {
  if (destroy_pending()) {
    return;
  }
  RenderWidgetHostViewBase::UpdateFrameSinkIdRegistration();
  browser_compositor_->GetDelegatedFrameHost()->SetIsFrameSinkIdOwner(
      is_frame_sink_id_owner());
}

const viz::FrameSinkId& RenderWidgetHostViewMac::GetFrameSinkId() const {
  return browser_compositor_->GetDelegatedFrameHost()->frame_sink_id();
}

bool RenderWidgetHostViewMac::ShouldRouteEvents() const {
  if (!host()) {
    return false;
  }
  // Event routing requires a valid frame sink (that is, that we be connected to
  // a ui::Compositor), which is not guaranteed to be the case.
  // https://crbug.com/844095
  if (!browser_compositor_ ||
      !browser_compositor_->GetRootFrameSinkId().is_valid()) {
    return false;
  }

  return !!host()->GetInputEventRouter();
}

void RenderWidgetHostViewMac::SendTouchpadZoomEvent(
    const WebGestureEvent* event) {
  if (destroy_pending()) {
    return;
  }
  CHECK(event->IsTouchpadZoomEvent(), base::NotFatalUntil::M152);
  if (ShouldRouteEvents()) {
    host()->GetInputEventRouter()->RouteGestureEvent(this, event,
                                                     ui::LatencyInfo());
    return;
  }
  host()->ForwardGestureEvent(*event);
}

void RenderWidgetHostViewMac::InjectTouchEvent(
    const WebTouchEvent& event,
    const ui::LatencyInfo& latency_info) {
  ScopedInputDispatchPin pin(this);
  scoped_refptr<ui::FilteredGestureProvider> protector(gesture_provider_);
  ui::FilteredGestureProvider::TouchHandlingResult result =
      protector->OnTouchEvent(MotionEventWeb(event));
  if (!result.succeeded || destroy_pending()) {
    return;
  }

  if (ShouldRouteEvents()) {
    WebTouchEvent touch_event(event);
    host()->GetInputEventRouter()->RouteTouchEvent(this, &touch_event,
                                                   latency_info);
  } else {
    host()->GetRenderInputRouter()->ForwardTouchEventWithLatencyInfo(
        event, latency_info);
  }
}

bool RenderWidgetHostViewMac::HasFallbackSurface() const {
  return browser_compositor_->GetDelegatedFrameHost()->HasFallbackSurface();
}

void RenderWidgetHostViewMac::OptOutFrameEviction() {
  browser_compositor_->GetDelegatedFrameHost()->OptOutFrameEviction();
}

bool RenderWidgetHostViewMac::TransformPointToCoordSpaceForView(
    const gfx::PointF& point,
    RenderWidgetHostViewInput* target_view,
    gfx::PointF* transformed_point) {
  if (target_view == this) {
    *transformed_point = point;
    return true;
  }

  return target_view->TransformPointToLocalCoordSpace(point, GetFrameSinkId(),
                                                      transformed_point);
}

viz::FrameSinkId RenderWidgetHostViewMac::GetRootFrameSinkId() {
  return browser_compositor_->GetRootFrameSinkId();
}

viz::SurfaceId RenderWidgetHostViewMac::GetCurrentSurfaceId() const {
  // |browser_compositor_| could be null if this method is called during its
  // destruction.
  if (!browser_compositor_)
    return viz::SurfaceId();
  return browser_compositor_->GetDelegatedFrameHost()->GetCurrentSurfaceId();
}

void RenderWidgetHostViewMac::ShutdownHost() {
  weak_factory_.InvalidateWeakPtrs();
  host()->ShutdownAndDestroyWidget(true);
  // Do not touch any members at this point, |this| has been deleted.
}

void RenderWidgetHostViewMac::SetActive(bool active) {
  auto weak_this = RenderWidgetHostViewBase::GetWeakPtr();
  if (host()) {
    UpdateActiveState(active);
    if (!weak_this) {
      return;
    }
    if (active) {
      if (HasFocus()) {
        host()->GotFocus();
        if (!weak_this) {
          return;
        }
      }
    } else {
      host()->LostFocus();
      if (!weak_this) {
        return;
      }
    }
  }
  // Always deactivate text input when becoming inactive, so that Secure Event
  // Input isn't left enabled for a focused password field in a window that is
  // no longer key. Don't gate deactivation on HasFocus(), which already returns
  // false once the window has resigned key. https://crbug.com/577708579
  if (!active || HasFocus()) {
    SetTextInputActive(active);
  }
  if (!active)
    UnlockPointer();
}

void RenderWidgetHostViewMac::ShowDefinitionForSelection() {
  // This will round-trip to the NSView to determine the selection range.
  ns_view_->ShowDictionaryOverlayForSelection();
}

void RenderWidgetHostViewMac::UpdateBackgroundColor() {
  // This is called by the embedding code prior to the first frame appearing,
  // to set a reasonable color to show before the web content generates its
  // first frame. This will be overridden by the web contents.
  CHECK(RenderWidgetHostViewBase::GetBackgroundColor(),
        base::NotFatalUntil::M152);
  SkColor color = *RenderWidgetHostViewBase::GetBackgroundColor();
  SetBackgroundLayerColor(color);
  browser_compositor_->SetBackgroundColor(color);
}

std::optional<SkColor> RenderWidgetHostViewMac::GetBackgroundColor() {
  // This is used to specify a color to temporarily show while waiting for web
  // content. This should never return transparent, since that will cause bugs
  // where views are initialized as having a transparent background
  // inappropriately.
  // https://crbug.com/735407
  std::optional<SkColor> color = RenderWidgetHostViewBase::GetBackgroundColor();
  return (color && *color == SK_ColorTRANSPARENT) ? SK_ColorWHITE : color;
}

viz::SurfaceId RenderWidgetHostViewMac::GetFallbackSurfaceIdForTesting() const {
  return browser_compositor_->GetDelegatedFrameHost()
      ->GetFallbackSurfaceIdForTesting();  // IN-TEST
}

void RenderWidgetHostViewMac::SetBackgroundLayerColor(SkColor color) {
  if (color == background_layer_color_)
    return;
  background_layer_color_ = color;
  ns_view_->SetBackgroundColor(color);
}

std::optional<DisplayFeature> RenderWidgetHostViewMac::GetDisplayFeature() {
  return display_feature_;
}

void RenderWidgetHostViewMac::DisableDisplayFeatureOverrideForEmulation() {
  display_feature_ = std::nullopt;
  host()->SynchronizeVisualProperties();
}

void RenderWidgetHostViewMac::OverrideDisplayFeatureForEmulation(
    const DisplayFeature* display_feature) {
  if (display_feature)
    display_feature_ = *display_feature;
  else
    display_feature_ = std::nullopt;
  host()->SynchronizeVisualProperties();
}

gfx::NativeViewAccessible
RenderWidgetHostViewMac::AccessibilityGetNativeViewAccessible() {
  return gfx::NativeViewAccessible(GetInProcessNSView());
}

gfx::NativeViewAccessible
RenderWidgetHostViewMac::AccessibilityGetNativeViewAccessibleForWindow() {
  if (remote_window_accessible_) {
    return gfx::NativeViewAccessible(
        (id<NSAccessibility>)remote_window_accessible_);
  }
  return gfx::NativeViewAccessible([GetInProcessNSView() window]);
}

ui::AXTreeID RenderWidgetHostViewMac::AccessibilityGetParentAXTreeID() {
  return parent_ax_tree_id_;
}

void RenderWidgetHostViewMac::SetTextInputActive(bool active) {
  bool should_enable_password_input = [active, this] {
    if (!active) {
      return false;
    }

    if (!this->GetActiveWidget()) {
      return false;
    }

    const ui::mojom::TextInputState* state =
        this->text_input_manager_->GetTextInputState();
    if (state->type == ui::TEXT_INPUT_TYPE_PASSWORD ||
        state->flags & ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD ||
        state->flags & ui::TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD) {
      return true;
    }

    return false;
  }();

  if (should_enable_password_input) {
    password_input_enabler_ =
        std::make_unique<ui::ScopedPasswordInputEnabler>();
  } else {
    password_input_enabler_.reset();
  }

  update_windows_timer_.Stop();
}

MouseWheelPhaseHandler* RenderWidgetHostViewMac::GetMouseWheelPhaseHandler() {
  return &mouse_wheel_phase_handler_;
}

void RenderWidgetHostViewMac::ShowSharePicker(
    const std::string& title,
    const std::string& text,
    const GURL& url,
    const std::vector<std::string>& file_paths,
    blink::mojom::ShareService::ShareCallback callback) {
  ns_view_->ShowSharingServicePicker(title, text, url, file_paths,
                                     std::move(callback));
}

///////////////////////////////////////////////////////////////////////////////
// RenderWidgetHostNSViewHostHelper and mojom::RenderWidgetHostNSViewHost
// implementation:

id RenderWidgetHostViewMac::GetAccessibilityElement() {
  return nil;
}

id RenderWidgetHostViewMac::GetRootBrowserAccessibilityElement() {
  if (auto* manager = host()->GetRootBrowserAccessibilityManager()) {
    if (auto* root = manager->GetBrowserAccessibilityRoot()) {
      return root->GetNativeViewAccessible().Get();
    }
  }
  return nil;
}

id RenderWidgetHostViewMac::GetFocusedBrowserAccessibilityElement() {
  return GetAccessibilityFocusedUIElement();
}

void RenderWidgetHostViewMac::SetAccessibilityWindow(NSWindow* window) {
  // When running in-process, just use the NSView's NSWindow as its own
  // accessibility element.
  remote_window_accessible_ = nil;
}

bool RenderWidgetHostViewMac::SyncIsWidgetForMainFrame(
    bool* is_for_main_frame) {
  *is_for_main_frame = !!host()->owner_delegate();
  return true;
}

void RenderWidgetHostViewMac::SyncIsWidgetForMainFrame(
    SyncIsWidgetForMainFrameCallback callback) {
  bool is_for_main_frame;
  SyncIsWidgetForMainFrame(&is_for_main_frame);
  std::move(callback).Run(is_for_main_frame);
}

void RenderWidgetHostViewMac::RequestShutdown() {
  if (!weak_factory_.HasWeakPtrs() && !destroy_pending()) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&RenderWidgetHostViewMac::ShutdownHost,
                                  weak_factory_.GetWeakPtr()));
  }
}

void RenderWidgetHostViewMac::OnFirstResponderChanged(bool is_first_responder) {
  if (destroy_pending()) {
    return;
  }
  if (is_first_responder_ == is_first_responder)
    return;
  is_first_responder_ = is_first_responder;
  accessibility_focus_overrider_.SetViewIsFirstResponder(is_first_responder_);

  // Propagate focus changes to RenderWidgetHost only under the following
  // conditions:
  //
  // - Headless mode:
  //   IsHeadless() implies there is no NSWindow, so force focus change
  //   propagation.
  //
  // - Gaining focus:
  //   - When Focus() is being explicitly requested (is_getting_focus is true),
  //   or
  //   - When the window is key.
  //   This avoids a race where claiming focus while the window is non-key could
  //   be treated as invalid, resulting in a subsequent resignFirstResponder
  //   overwriting the valid focus set by OnWindowIsKeyChanged.
  //
  // - Losing focus:
  //   - When the widget is currently focused. The widget can be the main
  //   frame's widget, or a guest view's widget.
  //   This prevents duplicate LostFocus notifications.
  if (destroy_pending()) {
    return;
  }

  auto weak_this = RenderWidgetHostViewBase::GetWeakPtr();
  if (is_first_responder_) {
    if (IsHeadless() || is_getting_focus_ || is_window_key_) {
      host()->GotFocus();
      if (!weak_this) {
        return;
      }
      SetTextInputActive(true);
    }
  } else {
    bool has_focused_widget =
        host()->delegate() &&
        host()->delegate()->GetRenderWidgetHostWithPageFocus() &&
        host()->delegate()->GetRenderWidgetHostWithPageFocus()->is_focused();
    if (IsHeadless() || has_focused_widget) {
      SetTextInputActive(false);
      if (!weak_this) {
        return;
      }
      host()->LostFocus();
    }
  }
}

void RenderWidgetHostViewMac::OnWindowIsKeyChanged(bool is_key) {
  if (is_window_key_ == is_key)
    return;
  is_window_key_ = is_key;
  accessibility_focus_overrider_.SetWindowIsKey(is_window_key_);
  if (!is_window_key_) {
    unbounded_surface_controller().Dismiss();
    SetTooltipText(std::u16string());
  }
  if (is_first_responder_)
    SetActive(is_key);
}

void RenderWidgetHostViewMac::OnBoundsInWindowChanged(
    const gfx::Rect& view_bounds_in_window_dip,
    bool attached_to_window) {
  bool view_size_changed =
      view_bounds_in_window_dip_.size() != view_bounds_in_window_dip.size();

  if (attached_to_window) {
    view_bounds_in_window_dip_ = view_bounds_in_window_dip;
  } else {
    // If not attached to a window, do not update the bounds origin (since it is
    // meaningless, and the last value is the best guess at the next meaningful
    // value).
    view_bounds_in_window_dip_.set_size(view_bounds_in_window_dip.size());
  }

  if (view_size_changed) {
    UpdateScreenInfo();
    if (cursor_manager_ && !destroy_pending()) {
      cursor_manager_->RefreshCursor();
    }
  }
}

void RenderWidgetHostViewMac::OnWindowFrameInScreenChanged(
    const gfx::Rect& window_frame_in_screen_dip) {
  if (destroy_pending()) {
    return;
  }
  if (window_frame_in_screen_dip_ == window_frame_in_screen_dip)
    return;

  window_frame_in_screen_dip_ = window_frame_in_screen_dip;
  if (host()->delegate())
    host()->delegate()->SendScreenRects();
  else
    host()->SendScreenRects();
}

void RenderWidgetHostViewMac::OnScreenInfosChanged(
    const display::ScreenInfos& screen_infos) {
  if (destroy_pending()) {
    return;
  }
  // Cache the screen infos, which may originate from a remote process that
  // hosts the associated NSWindow. The latest display::Screen info observed
  // directly in this process may be intermittently out-of-sync with that info.
  // Also, BrowserCompositorMac and RenderWidgetHostViewMac do not update their
  // cached screen info during auto-resize.
  new_screen_infos_from_shim_ = screen_infos;
  UpdateScreenInfo();
}

void RenderWidgetHostViewMac::BeginKeyboardEvent() {
  // TODO(crbug.com/527088952): CHECK-exclusion: Convert to CHECK once we are
  // sure this isn't hit.
  DCHECK(!in_keyboard_event_);
  in_keyboard_event_ = true;
  RenderWidgetHostImpl* widget_host = host();
  if (widget_host && widget_host->delegate()) {
    widget_host =
        widget_host->delegate()->GetFocusedRenderWidgetHost(widget_host);
  }
  if (widget_host) {
    keyboard_event_widget_process_id_ =
        widget_host->GetProcess()->GetDeprecatedID();
    keyboard_event_widget_routing_id_ = widget_host->GetRoutingID();
  }
}

void RenderWidgetHostViewMac::EndKeyboardEvent() {
  in_keyboard_event_ = false;
  keyboard_event_widget_process_id_ = 0;
  keyboard_event_widget_routing_id_ = 0;
}

void RenderWidgetHostViewMac::ForwardKeyboardEvent(
    const input::NativeWebKeyboardEvent& key_event,
    const ui::LatencyInfo& latency_info) {
  if (auto* widget_host = GetWidgetForKeyboardEvent()) {
    widget_host->ForwardKeyboardEventWithLatencyInfo(key_event, latency_info);
  }
}

void RenderWidgetHostViewMac::ForwardKeyboardEventWithCommands(
    const input::NativeWebKeyboardEvent& key_event,
    const ui::LatencyInfo& latency_info,
    std::vector<blink::mojom::EditCommandPtr> commands) {
  if (destroy_pending()) {
    return;
  }
  if (auto* widget_host = GetWidgetForKeyboardEvent()) {
    widget_host->ForwardKeyboardEventWithCommands(key_event, latency_info,
                                                  std::move(commands));
  }
}

void RenderWidgetHostViewMac::RouteOrProcessMouseEvent(
    const blink::WebMouseEvent& const_web_event) {
  if (destroy_pending()) {
    return;
  }
  blink::WebMouseEvent web_event = const_web_event;
  ui::LatencyInfo latency_info;
  latency_info.AddLatencyNumber(ui::INPUT_EVENT_LATENCY_UI_COMPONENT);
  if (ShouldRouteEvents()) {
    host()->GetInputEventRouter()->RouteMouseEvent(this, &web_event,
                                                   latency_info);
  } else {
    if (!IsPointerLocked() && GetRootView() == this) {
      if (input::CursorManager* cursor_manager = GetCursorManager();
          cursor_manager && !cursor_manager->HasViewUnderCursorOverride()) {
        cursor_manager->UpdateCursorPositionForMouseEvent(web_event);
      }
    }
    ProcessMouseEvent(web_event, latency_info);
  }

  // The tooltip is browser-side state that only changes when the renderer
  // sends a tooltip update, so it has to be cleared explicitly once the cursor
  // leaves the view. Otherwise a visible tooltip outlives the hover.
  if (web_event.GetType() == WebInputEvent::Type::kMouseLeave) {
    SetTooltipText(std::u16string());
  }
}

void RenderWidgetHostViewMac::RouteOrProcessTouchEvent(
    const blink::WebTouchEvent& const_web_event) {
  if (destroy_pending()) {
    return;
  }

  // Ignore cancels when no touch sequence is active.
  if (const_web_event.GetType() == WebInputEvent::Type::kTouchCancel &&
      !gesture_provider_->GetCurrentDownEvent()) {
    return;
  }

  blink::WebTouchEvent web_event = const_web_event;
  ScopedInputDispatchPin pin(this);
  scoped_refptr<ui::FilteredGestureProvider> protector(gesture_provider_);
  ui::FilteredGestureProvider::TouchHandlingResult result =
      protector->OnTouchEvent(MotionEventWeb(web_event));
  if (!result.succeeded || destroy_pending()) {
    return;
  }

  web_event.moved_beyond_slop_region = result.moved_beyond_slop_region;
  ui::LatencyInfo latency_info;
  latency_info.AddLatencyNumber(ui::INPUT_EVENT_LATENCY_UI_COMPONENT);
  if (ShouldRouteEvents()) {
    host()->GetInputEventRouter()->RouteTouchEvent(this, &web_event,
                                                   latency_info);
  } else {
    ProcessTouchEvent(web_event, latency_info);
  }
}

void RenderWidgetHostViewMac::RouteOrProcessWheelEvent(
    const blink::WebMouseWheelEvent& const_web_event) {
  if (destroy_pending()) {
    return;
  }
  blink::WebMouseWheelEvent web_event = const_web_event;
  ui::LatencyInfo latency_info;
  latency_info.AddLatencyNumber(ui::INPUT_EVENT_LATENCY_UI_COMPONENT);
  mouse_wheel_phase_handler_.AddPhaseIfNeededAndScheduleEndEvent(
      web_event, ShouldRouteEvents(), /*is_fling_capable=*/true);
  if (web_event.phase == blink::WebMouseWheelEvent::kPhaseEnded) {
    // A wheel end event is scheduled and will get dispatched if momentum
    // phase doesn't start in 100ms. Don't sent the wheel end event
    // immediately.
    return;
  }
  if (ShouldRouteEvents()) {
    host()->GetInputEventRouter()->RouteMouseWheelEvent(this, &web_event,
                                                        latency_info);
  } else {
    ProcessMouseWheelEvent(web_event, latency_info);
  }
}

void RenderWidgetHostViewMac::ForwardMouseEvent(
    const blink::WebMouseEvent& web_event) {
  if (host())
    host()->ForwardMouseEvent(web_event);

  if (web_event.GetType() == WebInputEvent::Type::kMouseLeave)
    SetTooltipText(std::u16string());
}

void RenderWidgetHostViewMac::ForwardWheelEvent(
    const blink::WebMouseWheelEvent& const_web_event) {
  blink::WebMouseWheelEvent web_event = const_web_event;
  mouse_wheel_phase_handler_.AddPhaseIfNeededAndScheduleEndEvent(
      web_event,
      /*should_route_event=*/false,
      /*is_fling_capable=*/true);
}

void RenderWidgetHostViewMac::PinchEvent(blink::WebGestureEvent event,
                                         bool is_synthetically_injected) {
  switch (event.GetType()) {
    case WebInputEvent::Type::kGesturePinchBegin:
      // Require a threshold be reached before the pinch has an effect.
      // Synthetic pinches are not subject to this threshold.
      pinch_has_reached_zoom_threshold_ = is_synthetically_injected;
      pinch_unused_amount_ = 1;
      break;
    case WebInputEvent::Type::kGesturePinchUpdate:
      if (!pinch_has_reached_zoom_threshold_) {
        pinch_unused_amount_ *= event.data.pinch_update.scale;
        if (pinch_unused_amount_ < 0.667 || pinch_unused_amount_ > 1.5) {
          pinch_has_reached_zoom_threshold_ = true;
        }
      }

      event.data.pinch_update.zoom_disabled =
          !pinch_has_reached_zoom_threshold_;
      break;
    case WebInputEvent::Type::kGesturePinchEnd:
      // Expected; no special handling required, just send the event.
      break;
    default:
      NOTREACHED();
  }

  SendTouchpadZoomEvent(&event);
}

void RenderWidgetHostViewMac::SmartMagnifyEvent(
    const blink::WebGestureEvent& smart_magnify_event) {
  SendTouchpadZoomEvent(&smart_magnify_event);
}

void RenderWidgetHostViewMac::ImeSetComposition(
    const std::u16string& text,
    const std::vector<ui::ImeTextSpan>& ime_text_spans,
    const gfx::Range& replacement_range,
    int selection_start,
    int selection_end) {
  if (auto* widget_host = GetWidgetForIme()) {
    widget_host->ImeSetComposition(text, ime_text_spans, replacement_range,
                                   selection_start, selection_end);
  }
}

void RenderWidgetHostViewMac::ImeCommitText(
    const std::u16string& text,
    const gfx::Range& replacement_range) {
  if (auto* widget_host = GetWidgetForIme()) {
    widget_host->ImeCommitText(text, std::vector<ui::ImeTextSpan>(),
                               replacement_range, 0);
  }
}

void RenderWidgetHostViewMac::ImeFinishComposingText() {
  if (auto* widget_host = GetWidgetForIme()) {
    widget_host->ImeFinishComposingText(false);
  }
}

void RenderWidgetHostViewMac::ImeCancelCompositionFromCocoa() {
  if (auto* widget_host = GetWidgetForIme()) {
    widget_host->ImeCancelComposition();
  }
}

void RenderWidgetHostViewMac::LookUpDictionaryOverlayFromRange(
    const gfx::Range& range) {
  content::RenderWidgetHostViewBase* focused_view =
      GetFocusedViewForTextSelection();
  if (!focused_view)
    return;

  RenderWidgetHostImpl* widget_host =
      RenderWidgetHostImpl::From(focused_view->GetRenderWidgetHost());
  if (!widget_host)
    return;

  int32_t target_widget_process_id =
      widget_host->GetProcess()->GetDeprecatedID();
  int32_t target_widget_routing_id = widget_host->GetRoutingID();
  TextInputClientMac::GetInstance()->GetStringFromRange(
      widget_host, range,
      base::BindOnce(&RenderWidgetHostViewMac::OnGotStringForDictionaryOverlay,
                     weak_factory_.GetWeakPtr(), target_widget_process_id,
                     target_widget_routing_id));
}

void RenderWidgetHostViewMac::LookUpDictionaryOverlayAtPoint(
    const gfx::PointF& root_point_in_dips) {
  if (!host() || !host()->GetInputEventRouter()) {
    return;
  }

  // The hit test takes and returns DIPs.
  gfx::PointF transformed_point;
  auto* view =
      host()->GetInputEventRouter()->GetRenderWidgetHostViewInputAtPoint(
          this, root_point_in_dips, &transformed_point);
  if (!view) {
    return;
  }

  // The renderer's coordinate system is physical pixels, so convert from
  // points. This has to happen after the hit test above, which takes points.
  transformed_point = gfx::ConvertPointToPixels(transformed_point,
                                                view->GetDeviceScaleFactor());

  RenderWidgetHostImpl* widget_host = RenderWidgetHostImpl::From(
      static_cast<RenderWidgetHostViewBase*>(view)->GetRenderWidgetHost());
  if (!widget_host)
    return;

  // For popups, do not support QuickLook.
  if (popup_parent_host_view_)
    return;

  int32_t target_widget_process_id =
      widget_host->GetProcess()->GetDeprecatedID();
  int32_t target_widget_routing_id = widget_host->GetRoutingID();
  TextInputClientMac::GetInstance()->GetStringAtPoint(
      widget_host, gfx::ToFlooredPoint(transformed_point),
      base::BindOnce(&RenderWidgetHostViewMac::OnGotStringForDictionaryOverlay,
                     weak_factory_.GetWeakPtr(), target_widget_process_id,
                     target_widget_routing_id));
}

bool RenderWidgetHostViewMac::SyncGetCharacterIndexAtPoint(
    const gfx::PointF& root_point,
    uint32_t* index) {
  *index = UINT32_MAX;

  if (!host() || !host()->GetInputEventRouter()) {
    return true;
  }

  // The hit test takes and returns DIPs.
  gfx::PointF transformed_point;
  auto* view =
      host()->GetInputEventRouter()->GetRenderWidgetHostViewInputAtPoint(
          this, root_point, &transformed_point);
  if (!view) {
    return true;
  }

  // The renderer's coordinate system is physical pixels, so convert from point
  // points; see LookUpDictionaryOverlayAtPoint().
  transformed_point = gfx::ConvertPointToPixels(transformed_point,
                                                view->GetDeviceScaleFactor());

  RenderWidgetHostImpl* widget_host = RenderWidgetHostImpl::From(
      static_cast<RenderWidgetHostViewBase*>(view)->GetRenderWidgetHost());
  if (!widget_host)
    return true;

  *index = TextInputClientMac::GetInstance()->SyncGetCharacterIndexAtPoint(
      widget_host, gfx::ToFlooredPoint(transformed_point));
  return true;
}

void RenderWidgetHostViewMac::SyncGetCharacterIndexAtPoint(
    const gfx::PointF& root_point,
    SyncGetCharacterIndexAtPointCallback callback) {
  uint32_t index;
  SyncGetCharacterIndexAtPoint(root_point, &index);
  std::move(callback).Run(index);
}

bool RenderWidgetHostViewMac::SyncGetFirstRectForRange(
    const gfx::Range& requested_range,
    gfx::Rect* rect,
    gfx::Range* actual_range,
    bool* success) {
  TRACE_EVENT1("ime", "RenderWidgetHostViewMac::SyncGetFirstRectForRange",
               "requested range", requested_range.ToString());

  *actual_range = requested_range;
  if (!GetFocusedWidget()) {
    *success = false;
    return true;
  }
  *success = true;

  GetCachedFirstRectResult cache_result =
      GetCachedFirstRectForCharacterRange(requested_range, rect, actual_range);
  base::UmaHistogramEnumeration("TextInputClient.GetCachedFirstRectResult",
                                cache_result);
  if (cache_result != GetCachedFirstRectResult::kFound) {
    // Cache the result of GetDeviceScaleFactor() before calling
    // GetFirstRectForRange() in case anything clear the ScreenInfos list while
    // waiting for the result.
    const float device_scale_factor = GetDeviceScaleFactor();

    // https://crbug.com/121917
    base::ScopedAllowBlocking allow_wait;
    // TODO(thakis): Pipe |actualRange| through TextInputClientMac machinery.
    gfx::Rect blink_rect =
        TextInputClientMac::GetInstance()->SyncGetFirstRectForRange(
            GetFocusedWidget(), requested_range);

    // With zoom-for-dsf, RenderWidgetHost coordinate system is physical points,
    // which means we have to scale the rect by the device scale factor.
    *rect = gfx::ScaleToEnclosingRect(blink_rect, 1.f / device_scale_factor);
  }

  // Ensure the returned rect is clamped to the viewport to prevent a
  // compromised renderer from placing IME windows outside the page.
  // See https://crbug.com/519210950.
  rect->AdjustToFit(gfx::Rect(GetVisibleViewportSize()));
  return true;
}

void RenderWidgetHostViewMac::SyncGetFirstRectForRange(
    const gfx::Range& requested_range,
    SyncGetFirstRectForRangeCallback callback) {
  gfx::Rect out_rect;
  gfx::Range out_actual_range;
  bool success;
  SyncGetFirstRectForRange(requested_range, &out_rect, &out_actual_range,
                           &success);
  std::move(callback).Run(out_rect, out_actual_range, success);
}

void RenderWidgetHostViewMac::GetFirstRectForRange(
    const gfx::Range& requested_range,
    GetFirstRectForRangeCallback callback) {
  TRACE_EVENT1("ime", "RenderWidgetHostViewMac::GetFirstRectForRange",
               "requested range", requested_range.ToString());
  RenderWidgetHostImpl* focused_widget = GetFocusedWidget();
  if (!focused_widget) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  // Ask the renderer for the bounds, since waiting for it here doesn't block
  // and the cache may only have approximate bounds (e.g. the caret's, when
  // kCachedFirstRectAllowRangeOutsideSelection is enabled).
  TextInputClientMac::GetInstance()->AsyncGetFirstRectForRange(
      focused_widget, requested_range,
      base::BindOnce(&RenderWidgetHostViewMac::OnGotFirstRectForRange,
                     weak_factory_.GetWeakPtr(), requested_range,
                     GetDeviceScaleFactor(), std::move(callback)));
}

void RenderWidgetHostViewMac::OnGotFirstRectForRange(
    const gfx::Range& requested_range,
    float device_scale_factor,
    GetFirstRectForRangeCallback callback,
    gfx::Rect blink_rect) {
  gfx::Rect rect =
      gfx::ScaleToEnclosingRect(blink_rect, 1.f / device_scale_factor);

  // If the renderer returns an empty rect, fall back to the cached bounds.
  if (rect.IsEmpty() && GetFocusedWidget()) {
    gfx::Rect cached_rect;
    if (GetCachedFirstRectForCharacterRange(requested_range, &cached_rect,
                                            /*actual_range=*/nullptr) ==
        GetCachedFirstRectResult::kFound) {
      rect = cached_rect;
    }
  }

  // Clamp to the viewport so that a compromised renderer can't place UI outside
  // the page. See https://crbug.com/519210950.
  rect.AdjustToFit(gfx::Rect(GetVisibleViewportSize()));
  std::move(callback).Run(rect);
}

void RenderWidgetHostViewMac::ExecuteEditCommand(const std::string& command) {
  if (host()->delegate()) {
    host()->delegate()->ExecuteEditCommand(command, std::nullopt);
  }
}

void RenderWidgetHostViewMac::Undo() {
  if (auto* delegate = GetFocusedRenderWidgetHostDelegate()) {
    delegate->Undo();
  }
}

void RenderWidgetHostViewMac::Redo() {
  if (auto* delegate = GetFocusedRenderWidgetHostDelegate()) {
    delegate->Redo();
  }
}

void RenderWidgetHostViewMac::Cut() {
  if (auto* delegate = GetFocusedRenderWidgetHostDelegate()) {
    delegate->Cut();
  }
}

void RenderWidgetHostViewMac::Copy() {
  if (auto* delegate = GetFocusedRenderWidgetHostDelegate()) {
    delegate->Copy();
  }
}

void RenderWidgetHostViewMac::CopyToFindPboard() {
  WebContents* web_contents = GetWebContents();
  if (web_contents)
    web_contents->CopyToFindPboard();
}

void RenderWidgetHostViewMac::CenterSelection() {
  WebContents* web_contents = GetWebContents();
  if (web_contents) {
    web_contents->CenterSelection();
  }
}

void RenderWidgetHostViewMac::Paste() {
  if (auto* delegate = GetFocusedRenderWidgetHostDelegate()) {
    delegate->Paste();
  }
}

void RenderWidgetHostViewMac::PasteAndMatchStyle() {
  if (auto* delegate = GetFocusedRenderWidgetHostDelegate()) {
    delegate->PasteAndMatchStyle();
  }
}

void RenderWidgetHostViewMac::SelectAll() {
  if (auto* delegate = GetFocusedRenderWidgetHostDelegate()) {
    delegate->SelectAll();
  }
}

bool RenderWidgetHostViewMac::SyncIsSpeaking(bool* is_speaking) {
  *is_speaking = ui::TextServicesContextMenu::IsSpeaking();
  return true;
}

void RenderWidgetHostViewMac::SyncIsSpeaking(SyncIsSpeakingCallback callback) {
  bool is_speaking;
  SyncIsSpeaking(&is_speaking);
  std::move(callback).Run(is_speaking);
}

void RenderWidgetHostViewMac::StartSpeaking() {
  RenderWidgetHostView* target = this;
  WebContents* web_contents = GetWebContents();
  if (web_contents) {
    content::BrowserPluginGuestManager* guest_manager =
        web_contents->GetBrowserContext()->GetGuestManager();
    if (guest_manager) {
      content::WebContents* guest =
          guest_manager->GetFullPageGuest(web_contents);
      if (guest) {
        target = guest->GetRenderWidgetHostView();
      }
    }
  }
  target->SpeakSelection();
}

void RenderWidgetHostViewMac::StopSpeaking() {
  ui::TextServicesContextMenu::StopSpeaking();
}

void RenderWidgetHostViewMac::GetRenderWidgetAccessibilityToken(
    GetRenderWidgetAccessibilityTokenCallback callback) {
  base::ProcessId pid = getpid();
  id element_id = GetNativeViewAccessible().Get();
  std::vector<uint8_t> token =
      ui::RemoteAccessibility::GetTokenForLocalElement(element_id);
  std::move(callback).Run(pid, token);
}

void RenderWidgetHostViewMac::SetRemoteAccessibilityWindowToken(
    const std::vector<uint8_t>& window_token) {
  if (window_token.empty()) {
    remote_window_accessible_ = nil;
  } else {
    remote_window_accessible_ =
        ui::RemoteAccessibility::GetRemoteElementFromToken(window_token);
  }
}

///////////////////////////////////////////////////////////////////////////////
// mojom::RenderWidgetHostNSViewHost functions that translate events and
// forward them to the RenderWidgetHostNSViewHostHelper implementation:

void RenderWidgetHostViewMac::ForwardKeyboardEventWithCommands(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event,
    const std::vector<uint8_t>& native_event_data,
    bool skip_if_unhandled,
    std::vector<blink::mojom::EditCommandPtr> edit_commands) {
  if (!input_event || !blink::WebInputEvent::IsKeyboardEventType(
                          input_event->Event().GetType())) {
    DLOG(ERROR) << "Absent or non-KeyboardEventType event.";
    return;
  }
  const blink::WebKeyboardEvent& keyboard_event =
      static_cast<const blink::WebKeyboardEvent&>(input_event->Event());
  input::NativeWebKeyboardEvent native_event(keyboard_event, gfx::NativeView());
  native_event.skip_if_unhandled = skip_if_unhandled;
  // The NSEvent constructed from the InputEvent sent over mojo is not even
  // close to the original NSEvent, resulting in all sorts of bugs. Use the
  // native event serialization to reconstruct the NSEvent.
  // https://crbug.com/919167,943197,964052
  native_event.os_event =
      ui::OwnedNSEvent(ui::EventFromData(native_event_data));
  ForwardKeyboardEventWithCommands(native_event, input_event->latency_info(),
                                   std::move(edit_commands));
}

void RenderWidgetHostViewMac::RouteOrProcessMouseEvent(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event) {
  if (!input_event ||
      !blink::WebInputEvent::IsMouseEventType(input_event->Event().GetType())) {
    DLOG(ERROR) << "Absent or non-MouseEventType event.";
    return;
  }
  const blink::WebMouseEvent& mouse_event =
      static_cast<const blink::WebMouseEvent&>(input_event->Event());
  RouteOrProcessMouseEvent(mouse_event);
}

void RenderWidgetHostViewMac::RouteOrProcessTouchEvent(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event) {
  if (!input_event ||
      !blink::WebInputEvent::IsTouchEventType(input_event->Event().GetType())) {
    DLOG(ERROR) << "Absent or non-TouchEventType event.";
    return;
  }
  const blink::WebTouchEvent& touch_event =
      static_cast<const blink::WebTouchEvent&>(input_event->Event());
  RouteOrProcessTouchEvent(touch_event);
}

void RenderWidgetHostViewMac::RouteOrProcessWheelEvent(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event) {
  if (!input_event || input_event->Event().GetType() !=
                          blink::WebInputEvent::Type::kMouseWheel) {
    DLOG(ERROR) << "Absent or non-MouseWheel event.";
    return;
  }
  const blink::WebMouseWheelEvent& wheel_event =
      static_cast<const blink::WebMouseWheelEvent&>(input_event->Event());
  RouteOrProcessWheelEvent(wheel_event);
}

void RenderWidgetHostViewMac::ForwardMouseEvent(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event) {
  if (!input_event ||
      !blink::WebInputEvent::IsMouseEventType(input_event->Event().GetType())) {
    DLOG(ERROR) << "Absent or non-MouseEventType event.";
    return;
  }
  const blink::WebMouseEvent& mouse_event =
      static_cast<const blink::WebMouseEvent&>(input_event->Event());
  ForwardMouseEvent(mouse_event);
}

void RenderWidgetHostViewMac::ForwardWheelEvent(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event) {
  if (!input_event || input_event->Event().GetType() !=
                          blink::WebInputEvent::Type::kMouseWheel) {
    DLOG(ERROR) << "Absent or non-MouseWheel event.";
    return;
  }
  const blink::WebMouseWheelEvent& wheel_event =
      static_cast<const blink::WebMouseWheelEvent&>(input_event->Event());
  ForwardWheelEvent(wheel_event);
}

void RenderWidgetHostViewMac::PinchEvent(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event,
    bool is_synthetically_injected) {
  if (!input_event || !blink::WebInputEvent::IsGestureEventType(
                          input_event->Event().GetType())) {
    DLOG(ERROR) << "Absent or non-GestureEventType event.";
    return;
  }
  blink::WebGestureEvent gesture_event =
      static_cast<const blink::WebGestureEvent&>(input_event->Event());
  PinchEvent(gesture_event, is_synthetically_injected);
}

void RenderWidgetHostViewMac::SmartMagnifyEvent(
    std::unique_ptr<blink::WebCoalescedInputEvent> input_event) {
  if (!input_event || !blink::WebInputEvent::IsGestureEventType(
                          input_event->Event().GetType())) {
    DLOG(ERROR) << "Absent or non-GestureEventType event.";
    return;
  }
  const blink::WebGestureEvent& gesture_event =
      static_cast<const blink::WebGestureEvent&>(input_event->Event());
  SmartMagnifyEvent(gesture_event);
}

void RenderWidgetHostViewMac::OnGotStringForDictionaryOverlay(
    int32_t target_widget_process_id,
    int32_t target_widget_routing_id,
    ui::mojom::AttributedStringPtr attributed_string,
    const gfx::Point& baseline_point_in_layout_space) {
  if (!attributed_string || attributed_string->string.empty()) {
    // The renderer has no attributed string for the point or the range. Use
    // NSPerformService(), which opens Dictionary.app.
    // This often just opens a blank dictionary, not the definition of |string|.
    // https://crbug.com/830047
    // This path will be taken, inappropriately, when a lookup gesture was
    // performed at a location that doesn't have text, but some text is
    // selected.
    // https://crbug.com/830906
    if (auto* selection = GetTextSelection()) {
      if (selection->is_masked()) {
        return;
      }
      const std::u16string& selected_text = selection->selected_text();
      NSString* ns_selected_text = base::SysUTF16ToNSString(selected_text);
      if ([ns_selected_text length] == 0)
        return;
      scoped_refptr<ui::UniquePasteboard> pasteboard = new ui::UniquePasteboard;
      if ([pasteboard->get() writeObjects:@[ ns_selected_text ]]) {
        NSPerformService(@"Look Up in Dictionary", pasteboard->get());
      }
    }
  } else {
    // By the time we get here |widget_host| might have been destroyed.
    // https://crbug.com/737032
    auto* widget_host = content::RenderWidgetHost::FromID(
        target_widget_process_id, target_widget_routing_id);
    // Layout space is physical pixels, but the transform below and ns_view_
    // expect DIPs. Scale to DIPs before transforming.
    gfx::PointF baseline_point =
        gfx::ScalePoint(gfx::PointF(baseline_point_in_layout_space),
                        1.f / GetDeviceScaleFactor());
    // Values from an out-of-process iframe are in the iframe's own coordinates,
    // which don't include its position or scale in the root view (such as from
    // a pinch-zoom), so convert them to the root view's coordinates here.
    RenderWidgetHostViewBase* target_view =
        widget_host ? RenderWidgetHostImpl::From(widget_host)->GetView()
                    : nullptr;
    gfx::Transform to_root;
    if (target_view &&
        target_view->GetTransformToViewCoordSpace(this, &to_root)) {
      baseline_point = to_root.MapPoint(baseline_point);
      std::optional<gfx::Vector2dF> scale =
          gfx::TryComputeTransform2dScaleComponents(to_root);
      if (scale && scale->y() > 0) {
        for (auto& attribute : attributed_string->attributes) {
          attribute->font_point_size *= scale->y();
        }
      }
    }

    ns_view_->ShowDictionaryOverlay(std::move(attributed_string),
                                    gfx::ToRoundedPoint(baseline_point));
  }
}

void RenderWidgetHostViewMac::SetTooltipText(
    const std::u16string& tooltip_text) {
  ns_view_->SetTooltipText(tooltip_text);
  if (tooltip_observer_for_testing_)
    tooltip_observer_for_testing_->OnTooltipTextUpdated(tooltip_text);
}

void RenderWidgetHostViewMac::UpdateWindowsNow() {
  [NSApp updateWindows];
}

std::pair<bool, bool>
RenderWidgetHostViewMac::MaybeUpdateScreenInfosForHiDPI() {
  // For HiDPI capture mode, adjust the device scale factor to
  // increase the rendered pixel count. |new_screen_infos| always contains
  // the unmodified original values for the display, and a copy of it is
  // saved in |screen_infos_|, with a modification applied if applicable.
  // When HiDPI mode is turned off (the scale override is 1.0), the original
  // |new_screen_infos| value gets copied unchanged to |screen_infos_|.
  display::ScreenInfos new_screen_infos = original_screen_infos_;
  const float old_device_scale_factor =
      new_screen_infos.current().device_scale_factor;
  new_screen_infos.mutable_current().device_scale_factor =
      old_device_scale_factor * scale_override_for_capture_;
  if (screen_infos_ != new_screen_infos) {
    DVLOG(1) << __func__ << ": Overriding device_scale_factor from "
             << old_device_scale_factor << " to "
             << new_screen_infos.current().device_scale_factor
             << " for capture.";
    const bool current_display_changed =
        new_screen_infos.current() != screen_infos_.current();
    screen_infos_ = new_screen_infos;
    return {true, current_display_changed};
  }
  return {false, false};
}

std::unique_ptr<UnboundedSurfaceWindow>
RenderWidgetHostViewMac::CreateUnboundedSurfaceWindow(
    const gfx::Rect& bounds_in_screen,
    base::WeakPtr<RenderWidgetHostViewBase> subframe_view) {
  // Unbounded surfaces are not supported for remote NSViews (e.g. PWAs).
  DCHECK(!remote_ns_view_);
  auto window = std::make_unique<UnboundedSurfaceWindowMac>(
      this, bounds_in_screen, std::move(subframe_view));
  // Blink only sends cursor changes, so seed the new window with the cursor
  // currently displayed; otherwise it would show the arrow until the cursor
  // next changes. The window applies it once the pointer enters.
  window->DisplayCursor(last_displayed_cursor_);
  return window;
}

bool RenderWidgetHostViewMac::IsHeadless() const {
  return GetInProcessNSView() && ![GetInProcessNSView() window];
}

Class GetRenderWidgetHostViewCocoaClassForTesting() {
  return [RenderWidgetHostViewCocoa class];
}

}  // namespace content
