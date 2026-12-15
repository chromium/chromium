// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/cocoa/native_widget_mac_ns_window_host.h"

#include <algorithm>
#include <tuple>
#include <utility>

#include "base/apple/foundation_util.h"
#include "base/base64.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/numerics/ranges.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/sys_string_conversions.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "components/remote_cocoa/app_shim/immersive_mode_controller_cocoa.h"
#include "components/remote_cocoa/app_shim/mouse_capture.h"
#include "components/remote_cocoa/app_shim/native_widget_mac_nswindow.h"
#include "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#include "components/remote_cocoa/browser/ns_view_ids.h"
#include "components/remote_cocoa/browser/window.h"
#include "components/remote_cocoa/common/native_widget_ns_window.mojom.h"
#include "mojo/public/cpp/bindings/self_owned_associated_receiver.h"
#include "ui/accelerated_widget_mac/window_resize_helper_mac.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/cocoa/animation_utils.h"
#include "ui/base/cocoa/nswindow_test_util.h"
#include "ui/base/cocoa/remote_accessibility_api.h"
#include "ui/base/cocoa/remote_layer_api.h"
#include "ui/base/cocoa/window_size_constants.h"
#include "ui/base/hit_test.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider_key.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/recyclable_compositor_mac.h"
#include "ui/display/screen.h"
#include "ui/events/cocoa/cocoa_event_utils.h"
#include "ui/gfx/geometry/dip_util.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/mac/coordinate_conversion.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/native_theme/native_theme_mac.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/cocoa/immersive_mode_reveal_client.h"
#include "ui/views/cocoa/native_widget_mac_event_monitor.h"
#include "ui/views/cocoa/text_input_host.h"
#include "ui/views/cocoa/tooltip_manager_mac.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_config.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/views_delegate.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/native_widget_mac.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_activation_delegate.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/views/word_lookup_client.h"

using remote_cocoa::mojom::NativeWidgetNSWindowInitParams;
using remote_cocoa::mojom::WindowVisibilityState;

namespace views {

namespace {

BASE_FEATURE(kAlwaysMoveWindowsToOriginalSpaces,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool g_move_windows_to_original_spaces_upon_restoration = false;

// Dummy implementation of the BridgedNativeWidgetHost interface. This structure
// exists to work around a bug wherein synchronous mojo calls to an associated
// interface can hang if the interface request is unbound. This structure is
// bound to the real host's interface, and then deletes itself only once the
// underlying connection closes.
// https://crbug.com/915572
class BridgedNativeWidgetHostDummy
    : public remote_cocoa::mojom::NativeWidgetNSWindowHost {
 public:
  BridgedNativeWidgetHostDummy() = default;
  ~BridgedNativeWidgetHostDummy() override = default;

 private:
  void OnVisibilityChanged(bool visible) override {}
  void OnSpaceActivationChanged(bool is_space_active) override {}
  void OnWindowOcclusionChanged(bool occluded) override {}
  void OnWindowNativeThemeChanged() override {}
  void OnViewSizeChanged(const gfx::Size& new_size) override {}
  void SetKeyboardAccessible(bool enabled) override {}
  void OnIsFirstResponderChanged(bool is_first_responder) override {}
  void OnMouseCaptureActiveChanged(bool capture_is_active) override {}
  void OnScrollEvent(std::unique_ptr<ui::Event> event) override {}
  void OnMouseEvent(std::unique_ptr<ui::Event> event) override {}
  void OnGestureEvent(std::unique_ptr<ui::Event> event) override {}
  void OnWindowGeometryChanged(
      const gfx::Rect& window_bounds_in_screen_dips,
      const gfx::Rect& content_bounds_in_screen_dips) override {}
  void OnWindowWillMove() override {}
  void OnWindowDidEndMove() override {}
  void OnWindowWillStartLiveResize() override {}
  void OnWindowDidEndLiveResize() override {}
  void OnWindowFullscreenTransitionStart(
      bool target_fullscreen_state) override {}
  void OnWindowFullscreenTransitionComplete(bool is_fullscreen) override {}
  void OnWindowMiniaturizedChanged(bool miniaturized) override {}
  void OnWindowZoomedChanged(bool zoomed) override {}
  void OnWindowDisplayChanged(const display::Display& display) override {}
  void OnWindowWillClose() override {}
  void OnWindowHasClosed() override {}
  void OnWindowKeyStatusChanged(bool is_key,
                                bool is_content_first_responder,
                                bool full_keyboard_access_enabled) override {}
  void OnWindowStateRestorationDataChanged(
      const std::vector<uint8_t>& data) override {}
  void OnVisibleOnAllWorkspacesChanged(bool visible) override {}
  void OnSheetModalShown() override {}
  void OnSheetModalClosed() override {}
  void OnImmersiveFullscreenToolbarRevealChanged(bool is_revealed) override {}
  void OnImmersiveFullscreenMenuBarRevealChanged(
      double reveal_amount) override {}
  void OnAutohidingMenuBarHeightChanged(int menu_bar_height) override {}
  void OnImmersiveFullscreenTitlebarFrameChanged(
      const gfx::Rect& frame) override {}
  void DoDialogButtonAction(ui::mojom::DialogButton button) override {}
  void OnFocusWindowToolbar() override {}
  void SetRemoteAccessibilityTokens(
      const std::vector<uint8_t>& window_token,
      const std::vector<uint8_t>& view_token) override {}
  void GetSheetOffsetY(GetSheetOffsetYCallback callback) override {
    float offset_y = 0;
    std::move(callback).Run(offset_y);
  }
  void DispatchKeyEventRemote(
      std::unique_ptr<ui::Event> event,
      DispatchKeyEventRemoteCallback callback) override {
    bool event_handled = false;
    std::move(callback).Run(event_handled);
  }
  void DispatchKeyEventToMenuControllerRemote(
      std::unique_ptr<ui::Event> event,
      DispatchKeyEventToMenuControllerRemoteCallback callback) override {
    ui::KeyEvent* key_event = event->AsKeyEvent();
    bool event_swallowed = false;
    std::move(callback).Run(event_swallowed, key_event->handled());
  }
  void DispatchMonitorEvent(std::unique_ptr<ui::Event> event,
                            bool target_is_this_window,
                            DispatchMonitorEventCallback callback) override {
    bool event_handled = false;
    std::move(callback).Run(event_handled);
  }
  void GetHasMenuController(GetHasMenuControllerCallback callback) override {
    bool has_menu_controller = false;
    std::move(callback).Run(has_menu_controller);
  }
  void GetHitTestResult(const gfx::Point& location_in_content,
                        GetHitTestResultCallback callback) override {
    remote_cocoa::mojom::HitTestResult hit_test_result =
        remote_cocoa::mojom::HitTestResult::kOther;
    std::move(callback).Run(hit_test_result);
  }
  void GetTooltipTextAt(const gfx::Point& location_in_content,
                        GetTooltipTextAtCallback callback) override {
    std::u16string new_tooltip_text;
    std::move(callback).Run(new_tooltip_text);
  }
  void GetIsFocusedViewTextual(
      GetIsFocusedViewTextualCallback callback) override {
    bool is_textual = false;
    std::move(callback).Run(is_textual);
  }
  void GetWidgetIsModal(GetWidgetIsModalCallback callback) override {
    bool widget_is_modal = false;
    std::move(callback).Run(widget_is_modal);
  }
  void GetDialogButtonInfo(ui::mojom::DialogButton button,
                           GetDialogButtonInfoCallback callback) override {
    bool exists = false;
    std::u16string label;
    bool is_enabled = false;
    bool is_default = false;
    std::move(callback).Run(exists, label, is_enabled, is_default);
  }
  void GetDoDialogButtonsExist(
      GetDoDialogButtonsExistCallback callback) override {
    bool buttons_exist = false;
    std::move(callback).Run(buttons_exist);
  }
  void GetShouldShowWindowTitle(
      GetShouldShowWindowTitleCallback callback) override {
    bool should_show_window_title = false;
    std::move(callback).Run(should_show_window_title);
  }
  void GetCanWindowBecomeKey(GetCanWindowBecomeKeyCallback callback) override {
    bool can_window_become_key = false;
    std::move(callback).Run(can_window_become_key);
  }
  void GetAlwaysRenderWindowAsKey(
      GetAlwaysRenderWindowAsKeyCallback callback) override {
    bool always_render_as_key = false;
    std::move(callback).Run(always_render_as_key);
  }
  void OnWindowCloseRequested(
      OnWindowCloseRequestedCallback callback) override {
    bool can_window_close = false;
    std::move(callback).Run(can_window_close);
  }
  void GetWindowFrameTitlebarHeight(
      GetWindowFrameTitlebarHeightCallback callback) override {
    bool override_titlebar_height = false;
    float titlebar_height = 0;
    std::move(callback).Run(override_titlebar_height, titlebar_height);
  }
  void GetRootViewAccessibilityToken(
      GetRootViewAccessibilityTokenCallback callback) override {
    std::vector<uint8_t> token;
    base::ProcessId pid = base::kNullProcessId;
    std::move(callback).Run(pid, token);
  }
  void ValidateUserInterfaceItem(
      int32_t command,
      ValidateUserInterfaceItemCallback callback) override {
    remote_cocoa::mojom::ValidateUserInterfaceItemResultPtr result =
        remote_cocoa::mojom::ValidateUserInterfaceItemResult::New();
    std::move(callback).Run(std::move(result));
  }
  void WillExecuteCommand(
      int32_t command,
      ui::mojom::WindowOpenDisposition window_open_disposition,
      bool is_before_first_responder,
      ExecuteCommandCallback callback) override {
    bool will_execute = false;
    std::move(callback).Run(will_execute);
  }
  void ExecuteCommand(int32_t command,
                      ui::mojom::WindowOpenDisposition window_open_disposition,
                      bool is_before_first_responder,
                      ExecuteCommandCallback callback) override {
    bool was_executed = false;
    std::move(callback).Run(was_executed);
  }
  void HandleAccelerator(const ui::Accelerator& accelerator,
                         bool require_priority_handler,
                         HandleAcceleratorCallback callback) override {
    bool was_handled = false;
    std::move(callback).Run(was_handled);
  }
};

std::map<uint64_t, NativeWidgetMacNSWindowHost*>& GetIdToWidgetHostImplMap() {
  static base::NoDestructor<std::map<uint64_t, NativeWidgetMacNSWindowHost*>>
      id_map;
  return *id_map;
}

uint64_t g_last_bridged_native_widget_id = 0;

}  // namespace

// static
NativeWidgetMacNSWindowHost* NativeWidgetMacNSWindowHost::GetFromNativeWindow(
    gfx::NativeWindow native_window) {
  NSWindow* window = native_window.GetNativeNSWindow();

  if (NativeWidgetMacNSWindow* widget_window =
          base::apple::ObjCCast<NativeWidgetMacNSWindow>(window)) {
    return GetFromId([widget_window bridgedNativeWidgetId]);
  }

  // If the window is a system created NSToolbarFullScreenWindow we need to do
  // some additional work to find the original window.
  // TODO(mek): Figure out how to make this work with remote remote_cocoa
  // windows.
  if (remote_cocoa::IsNSToolbarFullScreenWindow(window)) {
    NSWindow* original =
        remote_cocoa::OriginalHostingWindowFromFullScreenWindow(window);
    if (NativeWidgetMacNSWindow* widget_window =
            base::apple::ObjCCast<NativeWidgetMacNSWindow>(original)) {
      return GetFromId([widget_window bridgedNativeWidgetId]);
    }
  }

  return nullptr;  // Not created by NativeWidgetMac.
}

// static
NativeWidgetMacNSWindowHost* NativeWidgetMacNSWindowHost::GetFromNativeView(
    gfx::NativeView native_view) {
  return GetFromNativeWindow(
      gfx::NativeWindow(native_view.GetNativeNSView().window));
}

// static
const char NativeWidgetMacNSWindowHost::kMovedContentNSView[] =
    "kMovedContentNSView";

// static
void NativeWidgetMacNSWindowHost::SetMoveWindowsToOriginalSpacesUponRestoration(
    bool move) {
  g_move_windows_to_original_spaces_upon_restoration = move;
}

// static
NativeWidgetMacNSWindowHost* NativeWidgetMacNSWindowHost::GetFromId(
    uint64_t bridged_native_widget_id) {
  auto found = GetIdToWidgetHostImplMap().find(bridged_native_widget_id);
  if (found == GetIdToWidgetHostImplMap().end()) {
    return nullptr;
  }
  return found->second;
}

NativeWidgetMacNSWindowHost::NativeWidgetMacNSWindowHost(NativeWidgetMac* owner)
    : widget_id_(++g_last_bridged_native_widget_id),
      native_widget_mac_(owner),
      root_view_id_(remote_cocoa::GetNewNSViewId()),
      accessibility_focus_overrider_(this),
      text_input_host_(new TextInputHost(this)) {
  CHECK(GetIdToWidgetHostImplMap().find(widget_id_) ==
            GetIdToWidgetHostImplMap().end(),
        base::NotFatalUntil::M163);
  GetIdToWidgetHostImplMap().emplace(widget_id_, this);
  CHECK(owner, base::NotFatalUntil::M163);
}

NativeWidgetMacNSWindowHost::~NativeWidgetMacNSWindowHost() {
  // TODO(crbug.com/596839570): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(children_.empty());
  native_window_mapping_.reset();
  if (application_host_) {
    remote_ns_window_remote_.reset();
    application_host_->RemoveObserver(this);
    application_host_ = nullptr;
  }

  // Workaround for https://crbug.com/915572
  if (remote_ns_window_host_receiver_.is_bound()) {
    auto receiver = remote_ns_window_host_receiver_.Unbind();
    if (receiver.is_valid()) {
      mojo::MakeSelfOwnedAssociatedReceiver(
          std::make_unique<BridgedNativeWidgetHostDummy>(),
          std::move(receiver));
    }
  }

  // Ensure that |this| cannot be reached by its id while it is being destroyed.
  auto found = GetIdToWidgetHostImplMap().find(widget_id_);
  CHECK(found != GetIdToWidgetHostImplMap().end(), base::NotFatalUntil::M163);
  CHECK_EQ(found->second, this, base::NotFatalUntil::M163);
  GetIdToWidgetHostImplMap().erase(found);

  // Destroy the bridge first to prevent any calls back into this during
  // destruction.
  // TODO(ccameron): When all communication from |bridge_| to this goes through
  // the BridgedNativeWidgetHost, this can be replaced with closing that pipe.
  in_process_ns_window_bridge_.reset();
  DestroyCompositor();
}

Widget* NativeWidgetMacNSWindowHost::GetWidget() {
  return native_widget_mac_ ? native_widget_mac_->GetWidget() : nullptr;
}

NativeWidgetMacNSWindow* NativeWidgetMacNSWindowHost::GetInProcessNSWindow()
    const {
  return in_process_ns_window_;
}

gfx::NativeViewAccessible
NativeWidgetMacNSWindowHost::GetNativeViewAccessibleForNSView() const {
  if (in_process_ns_window_bridge_) {
    return gfx::NativeViewAccessible(in_process_ns_window_bridge_->ns_view());
  }
  return gfx::NativeViewAccessible(
      (id<NSAccessibility>)remote_view_accessible_);
}

gfx::NativeViewAccessible
NativeWidgetMacNSWindowHost::GetNativeViewAccessibleForNSWindow() const {
  if (in_process_ns_window_bridge_) {
    // AppKit requires the return of the NSWindow that contains `ns_view()`,
    // Failure to do so will result in VoiceOver not announcing focus changes.
    // Typically, this would be `ns_window()`, but in fullscreen mode,
    // the overlay window's contentView is moved to NSToolbarFullScreenWindow.
    // Regardless of the mode (fullscreen or not), `[ns_view() window]` would
    // always yield the correct NSWindow that contains `ns_view()`.
    return gfx::NativeViewAccessible(
        [in_process_ns_window_bridge_->ns_view() window]);
  }

  return gfx::NativeViewAccessible(
      (id<NSAccessibility>)remote_window_accessible_);
}

remote_cocoa::mojom::NativeWidgetNSWindow*
NativeWidgetMacNSWindowHost::GetNSWindowMojo() const {
  if (remote_ns_window_remote_) {
    return remote_ns_window_remote_.get();
  }
  if (in_process_ns_window_bridge_) {
    return in_process_ns_window_bridge_.get();
  }
  return nullptr;
}

void NativeWidgetMacNSWindowHost::CreateInProcessNSWindowBridge(
    NativeWidgetMacNSWindow* window) {
  in_process_ns_window_ = window;
  ns_window_style_mask_ = window.styleMask;
  in_process_ns_window_bridge_ =
      std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
          widget_id_, this, this, text_input_host_.get());
  in_process_ns_window_bridge_->SetWindow(in_process_ns_window_);
}

void NativeWidgetMacNSWindowHost::CreateRemoteNSWindow(
    remote_cocoa::ApplicationHost* application_host,
    remote_cocoa::mojom::CreateWindowParamsPtr window_create_params) {
  accessibility_focus_overrider_.SetAppIsRemote(true);
  application_host_ = application_host;
  application_host_->AddObserver(this);
  ns_window_style_mask_ = window_create_params->style_mask;

  // Create a local invisible window that will be used as the gfx::NativeWindow
  // handle to track this window in this process.
  {
    auto in_process_ns_window_create_params =
        remote_cocoa::mojom::CreateWindowParams::New();
    in_process_ns_window_create_params->style_mask =
        NSWindowStyleMaskBorderless;
    in_process_ns_window_ =
        remote_cocoa::NativeWidgetNSWindowBridge::CreateNSWindow(
            in_process_ns_window_create_params.get());
    [in_process_ns_window_ setBridgedNativeWidgetId:widget_id_];
    [in_process_ns_window_ setAlphaValue:0.0];
    in_process_view_id_mapping_ =
        std::make_unique<remote_cocoa::ScopedNSViewIdMapping>(
            root_view_id_, [in_process_ns_window_ contentView]);
    [in_process_ns_window_ enforceNeverMadeVisible];
  }

  // Initialize |remote_ns_window_remote_| to point to a bridge created by
  // |factory|.
  mojo::PendingAssociatedRemote<remote_cocoa::mojom::TextInputHost>
      text_input_host_remote;
  text_input_host_->BindReceiver(
      text_input_host_remote.InitWithNewEndpointAndPassReceiver());
  application_host_->GetApplication()->CreateNativeWidgetNSWindow(
      widget_id_, remote_ns_window_remote_.BindNewEndpointAndPassReceiver(),
      remote_ns_window_host_receiver_.BindNewEndpointAndPassRemote(
          ui::WindowResizeHelperMac::Get()->task_runner()),
      std::move(text_input_host_remote));

  // Create the window in its process, and attach it to its parent window.
  GetNSWindowMojo()->CreateWindow(std::move(window_create_params));
}

void NativeWidgetMacNSWindowHost::InitWindow(
    const Widget::InitParams& params,
    const gfx::Rect& initial_bounds_in_screen) {
  native_window_mapping_ =
      std::make_unique<remote_cocoa::ScopedNativeWindowMapping>(
          gfx::NativeWindow(in_process_ns_window_), application_host_,
          in_process_ns_window_bridge_.get(), GetNSWindowMojo());

  Widget* widget = GetWidget();
  widget_type_ = params.type;
  bool is_tooltip = params.type == Widget::InitParams::TYPE_TOOLTIP;
  if (!is_tooltip) {
    tooltip_manager_ = std::make_unique<TooltipManagerMac>(GetNSWindowMojo());
  }

  if (params.workspace.length()) {
    if (std::optional<std::vector<uint8_t>> restoration_data =
            base::Base64Decode(params.workspace);
        restoration_data.has_value()) {
      state_restoration_data_ = restoration_data.value();
    } else {
      DLOG(ERROR) << "Failed to decode a window's state restoration data.";
    }
  }

  // Initialize the window.
  {
    auto window_params = NativeWidgetNSWindowInitParams::New();
    window_params->modal_type = widget->widget_delegate()->GetModalType();
    window_params->is_translucent =
        params.opacity == Widget::InitParams::WindowOpacity::kTranslucent;
    window_params->is_tooltip = is_tooltip;

    // macOS likes to put shadows on most things. However, frameless windows
    // (with styleMask = NSWindowStyleMaskBorderless) default to no shadow. So
    // change that. ShadowType::kDrop is used for Menus, which get the same
    // shadow style on Mac.
    switch (params.shadow_type) {
      case Widget::InitParams::ShadowType::kNone:
        window_params->has_window_server_shadow = false;
        break;
      case Widget::InitParams::ShadowType::kDefault:
        // Controls should get views shadows instead of native shadows.
        window_params->has_window_server_shadow =
            params.type != Widget::InitParams::TYPE_CONTROL;
        break;
      case Widget::InitParams::ShadowType::kDrop:
        window_params->has_window_server_shadow = true;
        break;
    }  // No default case, to pick up new types.

    // Include "regular" windows without the standard frame in the window cycle.
    // These use NSWindowStyleMaskBorderless so do not get it by default.
    window_params->force_into_collection_cycle =
        widget_type_ == Widget::InitParams::TYPE_WINDOW &&
        params.remove_standard_frame;
    if (!state_restoration_data_.empty()) {
      window_params->state_restoration_data =
          remote_cocoa::mojom::StateRestorationData::New();
      window_params->state_restoration_data->appkit_restoration_data =
          state_restoration_data_;
      window_params->state_restoration_data->restore_space =
          g_move_windows_to_original_spaces_upon_restoration ||
          base::FeatureList::IsEnabled(kAlwaysMoveWindowsToOriginalSpaces);
    }

    GetNSWindowMojo()->InitWindow(std::move(window_params));
  }

  // Set a meaningful initial bounds. Note that except for frameless widgets
  // with no WidgetDelegate, the bounds will be set again by Widget after
  // initializing the non-client view. In the former case, if bounds were not
  // set at all, the creator of the Widget is expected to call SetBounds()
  // before calling Widget::Show() to avoid a kWindowSizeDeterminedLater-sized
  // (i.e. 1x1) window appearing.
  gfx::Rect initial_bounds = initial_bounds_in_screen;
  if (initial_bounds.IsEmpty()) {
    CHECK(initial_bounds.origin().IsOrigin())
        << "Mac only supports zero-sized windows at 0x0.";
    initial_bounds.set_size(GetWindowSizeForContentSize(
        gfx::Size(NSWidth(ui::kWindowSizeDeterminedLater),
                  NSHeight(ui::kWindowSizeDeterminedLater))));
  }
  UpdateLocalWindowFrame(initial_bounds);
  GetNSWindowMojo()->SetBounds(initial_bounds.origin(), initial_bounds.size(),
                               widget->GetMinimumSize(), std::nullopt);

  // Widgets for UI controls (usually layered above web contents) start visible.
  if (widget_type_ == Widget::InitParams::TYPE_CONTROL) {
    SetVisibilityState(WindowVisibilityState::kShowInactive);
  }
}

void NativeWidgetMacNSWindowHost::CloseWindowNow() {
  bool is_out_of_process = !in_process_ns_window_bridge_;
  // Note that CloseWindowNow may delete |this| for in-process windows.
  if (GetNSWindowMojo()) {
    GetNSWindowMojo()->CloseWindowNow();
  }

  // If it is out-of-process, then simulate the calls that would have been
  // received during window closure. Because the window closure is initiated
  // synchronously from the browser process, we immediately run the window
  // tear-down notifications.
  if (is_out_of_process) {
    OnWindowWillClose();
    while (!children_.empty()) {
      children_.front()->CloseWindowNow();
    }
    OnWindowHasClosed();
  }
}

void NativeWidgetMacNSWindowHost::SetBoundsInScreen(const gfx::Rect& bounds) {
  Widget* widget = GetWidget();
  if (!widget) {
    return;
  }
  DCHECK(!bounds.IsEmpty() || !widget->GetMinimumSize().IsEmpty())
      << "Zero-sized windows are not supported on Mac";
  UpdateLocalWindowFrame(bounds);

  // `SetBounds()` accepts an optional maximum size, while
  // `Widget::GetMaximumSize()` uses an empty size to represent "no maximum
  // size", so we convert between those here.
  std::optional<gfx::Size> maximum_size = widget->GetMaximumSize();
  if (maximum_size->IsEmpty()) {
    maximum_size = std::nullopt;
  }

  GetNSWindowMojo()->SetBounds(bounds.origin(), bounds.size(),
                               widget->GetMinimumSize(), maximum_size);

  if (remote_ns_window_remote_) {
    gfx::Rect window_in_screen =
        gfx::ScreenRectFromNSRect([in_process_ns_window_ frame]);
    gfx::Rect content_in_screen = GetAdjustedContentBoundsInScreen();

    OnWindowGeometryChanged(window_in_screen, content_in_screen);
  }
}

void NativeWidgetMacNSWindowHost::SetSize(const gfx::Size& size) {
  Widget* widget = GetWidget();
  if (!widget) {
    return;
  }
  DCHECK(!size.IsEmpty() || !widget->GetMinimumSize().IsEmpty())
      << "Zero-sized windows are not supported on Mac";
  GetNSWindowMojo()->SetBounds(std::nullopt, size, widget->GetMinimumSize(),
                               std::nullopt);

  if (remote_ns_window_remote_) {
    // Reflecting the logic above in SetBoundsInScreen, update our local
    // version of what we think the bounds of the window are. These bounds
    // are going to be not quite correct until OnWindowGeometryChanged is
    // called by the remote process but this is better than keeping the old
    // bounds around as code might try to make decisions based on the current
    // perceived bounds of the window.
    gfx::Rect bounds(GetWindowBoundsInScreen().origin(), size);
    UpdateLocalWindowFrame(bounds);

    gfx::Rect window_in_screen =
        gfx::ScreenRectFromNSRect([in_process_ns_window_ frame]);
    gfx::Rect content_in_screen = GetAdjustedContentBoundsInScreen();

    OnWindowGeometryChanged(window_in_screen, content_in_screen);
  }
}

void NativeWidgetMacNSWindowHost::CenterWindow(const gfx::Size& content_size) {
  Widget* widget = GetWidget();
  if (!widget) {
    return;
  }
  // Apply the size constraints before centering, rather than leaving that to
  // the NSWindow, so that the window is centered at its final size.
  gfx::Size clamped_content_size = content_size;
  clamped_content_size.SetToMax(widget->GetMinimumSize());
  if (const gfx::Size maximum_size = widget->GetMaximumSize();
      !maximum_size.IsEmpty()) {
    clamped_content_size.SetToMin(maximum_size);
  }
  const gfx::Size window_size =
      GetWindowSizeForContentSize(clamped_content_size);
  SetBoundsInScreen(
      gfx::Rect(GetCenteredWindowOrigin(window_size), window_size));
}

void NativeWidgetMacNSWindowHost::SetFullscreen(bool fullscreen,
                                                int64_t target_display_id) {
  // Note that when the NSWindow begins a fullscreen transition, the value of
  // |target_fullscreen_state_| updates via OnWindowFullscreenTransitionStart.
  // The update here is necessary for the case where we are currently in
  // transition (and therefore OnWindowFullscreenTransitionStart will not be
  // called until the current transition completes).
  target_fullscreen_state_ = fullscreen;

  if (target_fullscreen_state_) {
    GetNSWindowMojo()->EnterFullscreen(target_display_id);
  } else {
    GetNSWindowMojo()->ExitFullscreen();
  }
}

void NativeWidgetMacNSWindowHost::SetRootView(views::View* root_view) {
  if (root_view_) {
    DropRootViewReferences();
  }
  root_view_ = root_view;
  if (root_view_) {
    root_view_observation_.Observe(root_view);
    // TODO(ccameron): Drag-drop functionality does not yet run over mojo.
    if (in_process_ns_window_bridge_) {
      drag_drop_client_ = std::make_unique<DragDropClientMac>(
          in_process_ns_window_bridge_.get(), root_view_);
    }
  }
}

void NativeWidgetMacNSWindowHost::CreateCompositor(
    const Widget::InitParams& params) {
  CHECK(!compositor_, base::NotFatalUntil::M163);
  CHECK(!layer(), base::NotFatalUntil::M163);
  CHECK(ViewsDelegate::GetInstance(), base::NotFatalUntil::M163);

  // "Infer" must be handled by ViewsDelegate::OnBeforeWidgetInit().
  CHECK_NE(Widget::InitParams::WindowOpacity::kInferred, params.opacity,
           base::NotFatalUntil::M163);
  bool translucent =
      params.opacity == Widget::InitParams::WindowOpacity::kTranslucent;

  // Create the layer.
  SetLayer(ui::Layer::Create(params.layer_type));
  layer()->SetName(params.name.empty() ? "NativeWidgetMacNSWindowHost"
                                       : params.name);
  layer()->set_delegate(this);
  layer()->SetFillsBoundsOpaquely(!translucent);

  // Create the compositor and attach the layer to it.
  ui::ContextFactory* context_factory =
      ViewsDelegate::GetInstance()->GetContextFactory();
  CHECK(context_factory, base::NotFatalUntil::M163);
  compositor_ = std::make_unique<ui::RecyclableCompositorMac>(context_factory);
  compositor_->widget()->SetNSView(this);
  compositor_->compositor()->SetBackgroundColor(
      translucent ? SK_ColorTRANSPARENT : SK_ColorWHITE);
  compositor_->compositor()->SetRootLayer(layer());

  // The compositor is locked (prevented from producing frames) until the widget
  // is made visible unless the window was created in headless mode in which
  // case it will never become visible but we want its compositor to produce
  // frames for screenshooting and screencasting.
  UpdateCompositorProperties();
  layer()->SetVisible(is_visible_ || video_capture_count_ > 0);
  if (is_visible_ || display::Screen::Get()->IsHeadless() ||
      video_capture_count_ > 0) {
    compositor_->Unsuspend();
  }

  // Register the CGWindowID (used to identify this window for video capture)
  // when it is received. Note that this is done at this moment (as opposed to
  // as a callback to CreateWindow) so that we can associate the CGWindowID with
  // the (now existing) compositor.
  auto lambda = [](NativeWidgetMacNSWindowHost* host, uint32_t cg_window_id) {
    if (!host->compositor_ || cg_window_id == kCGNullWindowID) {
      return;
    }
    host->scoped_cg_window_id_ =
        std::make_unique<remote_cocoa::ScopedCGWindowID>(
            cg_window_id, host->compositor_->compositor()->frame_sink_id());
  };
  GetNSWindowMojo()->InitCompositorView(
      base::BindOnce(lambda, base::Unretained(this)));
}

void NativeWidgetMacNSWindowHost::UpdateCompositorProperties() {
  if (!compositor_) {
    return;
  }
  layer()->SetBounds(gfx::Rect(content_bounds_in_screen_.size()));
  // Mac device scale factor is always an integer so the result here is an
  // integer pixel size.
  gfx::Size content_bounds_in_pixels =
      gfx::ToRoundedSize(gfx::ConvertSizeToPixels(
          content_bounds_in_screen_.size(), display_.device_scale_factor()));
  compositor_->UpdateSurface(
      content_bounds_in_pixels, display_.device_scale_factor(),
      display_.GetColorSpaces(), display_.id(), display_.display_frequency());
}

void NativeWidgetMacNSWindowHost::DestroyCompositor() {
  occlusion_hide_timer_.Stop();
  if (layer()) {
    // LayerOwner supports a change in ownership, e.g., to animate a closing
    // window, but that won't work as expected for the root layer in
    // NativeWidgetNSWindowBridge.
    CHECK_EQ(this, layer()->owner(), base::NotFatalUntil::M163);
    layer()->CompleteAllAnimations();
  }
  DestroyLayer();
  scoped_cg_window_id_.reset();
  if (!compositor_) {
    return;
  }
  compositor_->widget()->ResetNSView();
  compositor_->compositor()->SetRootLayer(nullptr);
  compositor_.reset();
}

bool NativeWidgetMacNSWindowHost::SetWindowTitle(const std::u16string& title) {
  if (window_title_ == title) {
    return false;
  }
  window_title_ = title;
  GetNSWindowMojo()->SetWindowTitle(window_title_);
  return true;
}

void NativeWidgetMacNSWindowHost::OnWidgetInitDone() {
  Widget* widget = GetWidget();
  if (widget) {
    if (DialogDelegate* dialog =
            widget->widget_delegate()->AsDialogDelegate()) {
      dialog->AddObserver(this);
    }
  }
}

bool NativeWidgetMacNSWindowHost::RedispatchKeyEvent(NSEvent* event) {
  // If the target window is in-process, then redispatch the event directly,
  // and give an accurate return value.
  if (in_process_ns_window_bridge_) {
    return in_process_ns_window_bridge_->RedispatchKeyEvent(event);
  }

  // If the target window is out of process then always report the event as
  // handled (because it should never be handled in this process).
  GetNSWindowMojo()->RedispatchKeyEvent(ui::EventToData(event));
  return true;
}

gfx::Rect NativeWidgetMacNSWindowHost::GetContentBoundsInScreen() const {
  return content_bounds_in_screen_;
}

gfx::Rect NativeWidgetMacNSWindowHost::GetRestoredBounds() const {
  if (target_fullscreen_state_ || in_fullscreen_transition_) {
    return window_bounds_before_fullscreen_;
  }
  return window_bounds_in_screen_;
}

const std::vector<uint8_t>&
NativeWidgetMacNSWindowHost::GetWindowStateRestorationData() const {
  return state_restoration_data_;
}

void NativeWidgetMacNSWindowHost::SetNativeWindowProperty(const char* name,
                                                          void* value) {
  if (value) {
    native_window_properties_[name] = value;
  } else {
    native_window_properties_.erase(name);
  }
}

void* NativeWidgetMacNSWindowHost::GetNativeWindowProperty(
    const char* name) const {
  auto found = native_window_properties_.find(name);
  if (found == native_window_properties_.end()) {
    return nullptr;
  }
  return found->second;
}

void NativeWidgetMacNSWindowHost::SetParent(
    NativeWidgetMacNSWindowHost* new_parent) {
  if (new_parent == parent_) {
    return;
  }

  if (parent_) {
    auto found = std::ranges::find(parent_->children_, this);
    CHECK(found != parent_->children_.end(), base::NotFatalUntil::M163);
    parent_->children_.erase(found);
    parent_ = nullptr;
  }

  // We can only re-parent to another Widget if that Widget is hosted in the
  // same process that we were already hosted by. If this is not the case, just
  // close the Widget.
  // https://crbug.com/957927
  remote_cocoa::ApplicationHost* new_application_host =
      new_parent ? new_parent->application_host() : application_host_.get();
  if (new_application_host != application_host_) {
    DLOG(ERROR) << "Cannot migrate views::NativeWidget to another process, "
                   "closing it instead.";
    GetNSWindowMojo()->CloseWindow();
    return;
  }

  parent_ = new_parent;
  if (parent_) {
    parent_->children_.push_back(this);
    GetNSWindowMojo()->SetParent(parent_->bridged_native_widget_id());
  } else {
    GetNSWindowMojo()->SetParent(0);
  }
}

void NativeWidgetMacNSWindowHost::OnNativeViewHostAttach(const View* view,
                                                         NSView* native_view) {
  CHECK_EQ(0u, attached_native_view_host_views_.count(view),
           base::NotFatalUntil::M163);
  attached_native_view_host_views_[view] = native_view;
  if (Widget* widget = GetWidget()) {
    widget->ReorderNativeViews();
  }
}

void NativeWidgetMacNSWindowHost::OnNativeViewHostDetach(const View* view) {
  auto it = attached_native_view_host_views_.find(view);
  CHECK(it != attached_native_view_host_views_.end(),
        base::NotFatalUntil::M163);
  attached_native_view_host_views_.erase(it);
}

void NativeWidgetMacNSWindowHost::ReorderChildViews() {
  if (!root_view_) {
    return;
  }

  // Get the ordering for the NSViews in |attached_native_view_host_views_|.
  std::vector<NSView*> attached_subviews;
  GetAttachedNativeViewHostViewsRecursive(root_view_, &attached_subviews);

  // Convert to NSView ids that can go over mojo. If need be, create temporary
  // NSView ids.
  std::vector<uint64_t> attached_subview_ids;
  std::list<remote_cocoa::ScopedNSViewIdMapping> temp_ids;
  for (NSView* subview : attached_subviews) {
    uint64_t ns_view_id = remote_cocoa::GetIdFromNSView(subview);
    if (!ns_view_id) {
      // Subviews that do not already have an id will not work if the target is
      // in a different process.
      CHECK(in_process_ns_window_bridge_, base::NotFatalUntil::M163);
      ns_view_id = remote_cocoa::GetNewNSViewId();
      temp_ids.emplace_back(ns_view_id, subview);
    }
    attached_subview_ids.push_back(ns_view_id);
  }
  GetNSWindowMojo()->SortSubviews(attached_subview_ids);
}

bool NativeWidgetMacNSWindowHost::IsWindowKey() const {
  if (WidgetActivationDelegate::Get()) {
    auto* widget =
        native_widget_mac_ ? native_widget_mac_->GetWidget() : nullptr;
    return WidgetActivationDelegate::Get()->IsActive(widget);
  }
  return is_window_key_;
}

void NativeWidgetMacNSWindowHost::SetVisibilityState(
    remote_cocoa::mojom::WindowVisibilityState new_state) {
  // On macOS 14 an application can't generally activate themselves. If we're
  // trying to activate a window in a remote application host, this yield
  // should make sure this works as long as chrome is the currently active
  // application.
  if (@available(macOS 14, *)) {
    if (application_host_ &&
        new_state == WindowVisibilityState::kShowAndActivateWindow) {
      [NSApp yieldActivationToApplicationWithBundleIdentifier:
                 base::SysUTF8ToNSString(application_host_->bundle_id())];
    }
  }

  GetNSWindowMojo()->SetVisibilityState(new_state);

  if (WidgetActivationDelegate::Get()) {
    WidgetActivationDelegate::Get()->MaybeActivate(
        GetWidget(),
        new_state == WindowVisibilityState::kShowAndActivateWindow);
  }
}

void NativeWidgetMacNSWindowHost::GetAttachedNativeViewHostViewsRecursive(
    View* view,
    std::vector<NSView*>* order) const {
  auto found = attached_native_view_host_views_.find(view);
  if (found != attached_native_view_host_views_.end()) {
    order->push_back(found->second);
  }
  for (View* child : view->children()) {
    GetAttachedNativeViewHostViewsRecursive(child, order);
  }
}

void NativeWidgetMacNSWindowHost::UpdateLocalWindowFrame(
    const gfx::Rect& frame) {
  if (!remote_ns_window_remote_) {
    return;
  }
  [in_process_ns_window_ setFrame:gfx::ScreenRectToNSRect(frame)
                          display:NO
                          animate:NO];
}

void NativeWidgetMacNSWindowHost::DropRootViewReferences() {
  root_view_ = nullptr;
  root_view_observation_.Reset();
  drag_drop_client_.reset();
}

gfx::Rect NativeWidgetMacNSWindowHost::GetAdjustedContentBoundsInScreen() {
  gfx::Rect content_in_screen = gfx::ScreenRectFromNSRect([in_process_ns_window_
      contentRectForFrameRect:[in_process_ns_window_ frame]]);
  gfx::Size content_in_screen_size = content_in_screen.size();

  const std::optional<gfx::Size> maximum_size =
      native_widget_mac_->GetWidget()->GetMaximumSize();
  if (maximum_size.has_value() && !maximum_size->IsEmpty()) {
    content_in_screen_size.SetToMin(maximum_size.value());
  }

  const std::optional<gfx::Size> minimum_size =
      native_widget_mac_->GetWidget()->GetMinimumSize();
  if (minimum_size.has_value() && !minimum_size->IsEmpty()) {
    content_in_screen_size.SetToMax(minimum_size.value());
  }

  content_in_screen.set_size(content_in_screen_size);
  return content_in_screen;
}

gfx::Size NativeWidgetMacNSWindowHost::GetWindowSizeForContentSize(
    const gfx::Size& content_size) const {
  NSRect frame_rect =
      [NSWindow frameRectForContentRect:NSMakeRect(0, 0, content_size.width(),
                                                   content_size.height())
                              styleMask:ns_window_style_mask_];
  return gfx::Size(NSWidth(frame_rect), NSHeight(frame_rect));
}

gfx::Point NativeWidgetMacNSWindowHost::GetCenteredWindowOrigin(
    const gfx::Size& window_size) const {
  // Like on other platforms, center the window over its parent, or, if it has
  // no parent, on the display that it is on. Only consider the work area of
  // the display (i.e. not under the menu bar or the Dock).
  const gfx::Rect reference_bounds =
      parent_ ? parent_->GetWindowBoundsInScreen()
              : gfx::ScreenRectFromNSRect([in_process_ns_window_ frame]);
  const gfx::Rect work_area =
      display::Screen::Get()->GetDisplayMatching(reference_bounds).work_area();
  const gfx::Rect center_bounds =
      parent_ ? gfx::IntersectRects(reference_bounds, work_area) : work_area;
  gfx::Point origin =
      center_bounds.CenterPoint() -
      gfx::Vector2d(window_size.width() / 2, window_size.height() / 2);

  // Keep the window within the work area. If the window does not fit, keep
  // its right and top edges in the work area.
  origin.set_x(std::min(std::max(origin.x(), work_area.x()),
                        work_area.right() - window_size.width()));
  origin.set_y(
      std::max(std::min(origin.y(), work_area.bottom() - window_size.height()),
               work_area.y()));
  return origin;
}

std::unique_ptr<NativeWidgetMacEventMonitor>
NativeWidgetMacNSWindowHost::AddEventMonitor(
    NativeWidgetMacEventMonitor::Client* client) {
  // Enable the local event monitor if this is the first registered monitor.
  if (event_monitors_.empty()) {
    GetNSWindowMojo()->SetLocalEventMonitorEnabled(true);
  }

  // Add the new monitor to `event_monitors_`.
  auto* monitor = new NativeWidgetMacEventMonitor(client);
  event_monitors_.push_back(monitor);

  // Set up `monitor`'s remove closure to remove it from `event_monitors_`.
  auto remove_lambda = [](base::WeakPtr<NativeWidgetMacNSWindowHost> weak_this,
                          NativeWidgetMacEventMonitor* monitor) {
    if (!weak_this) {
      return;
    }
    auto found = std::ranges::find(weak_this->event_monitors_, monitor);
    CHECK(found != weak_this->event_monitors_.end());
    weak_this->event_monitors_.erase(found);

    // Disable the local event monitor when the last one is removed. The bridge
    // may already be gone if this runs during host teardown, where the
    // monitor's owner outlives the bridge.
    if (weak_this->event_monitors_.empty()) {
      if (auto* mojo = weak_this->GetNSWindowMojo()) {
        mojo->SetLocalEventMonitorEnabled(false);
      }
    }
  };
  monitor->remove_closure_runner_.ReplaceClosure(
      base::BindOnce(remove_lambda, weak_factory_.GetWeakPtr(), monitor));

  return base::WrapUnique<NativeWidgetMacEventMonitor>(monitor);
}

// static
NSView* NativeWidgetMacNSWindowHost::GetGlobalCaptureView() {
  // TODO(ccameron): This will not work across process boundaries.
  return
      [remote_cocoa::CocoaMouseCapture::GetGlobalCaptureWindow() contentView];
}

void NativeWidgetMacNSWindowHost::CanGoBack(bool can_go_back) {
  GetNSWindowMojo()->SetCanGoBack(can_go_back);
}

void NativeWidgetMacNSWindowHost::CanGoForward(bool can_go_forward) {
  GetNSWindowMojo()->SetCanGoForward(can_go_forward);
}

void NativeWidgetMacNSWindowHost::SetAllowScreenshots(bool allow) {
  GetNSWindowMojo()->SetAllowScreenshots(allow);
  allow_screenshots_ = allow;
}

bool NativeWidgetMacNSWindowHost::AllowScreenshots() const {
  // The `setSharingType` call in `SetAllowScreenshots()` doesn't actually
  // change the value returned by NSWindow::sharingType. The official
  // documentation doesn't even mention setSharingType, see
  // https://developer.apple.com/documentation/appkit/nswindow/1419729-sharingtype
  //
  // Using `allow_screenshots_` is a workaround to be able to know the actual
  // value `SetAllowScreenshots()` was called with. Note that, as on Windows,
  // this is the state requested for this window: the window may still be
  // excluded from capture because one of its ancestors is.
  return allow_screenshots_;
}

void NativeWidgetMacNSWindowHost::SetColorMode(
    ui::ColorProviderKey::ColorMode color_mode) {
  GetNSWindowMojo()->SetColorMode(color_mode);
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost, remote_cocoa::BridgedNativeWidgetHostHelper:

id NativeWidgetMacNSWindowHost::GetNativeViewAccessible() {
  return root_view_ ? root_view_->GetNativeViewAccessible().Get() : nil;
}

void NativeWidgetMacNSWindowHost::DispatchKeyEvent(ui::KeyEvent* event) {
  if (root_view_) {
    std::ignore =
        root_view_->GetWidget()->GetInputMethod()->DispatchKeyEvent(event);
  }
}

bool NativeWidgetMacNSWindowHost::DispatchKeyEventToMenuController(
    ui::KeyEvent* event) {
  if (!root_view_) {
    return false;
  }
  MenuController* menu_controller =
      MenuController::GetForOwnerWidget(root_view_->GetWidget());
  if (menu_controller) {
    return menu_controller->OnWillDispatchKeyEvent(event) ==
           ui::POST_DISPATCH_NONE;
  }
  return false;
}

remote_cocoa::DragDropClient* NativeWidgetMacNSWindowHost::GetDragDropClient() {
  return drag_drop_client_.get();
}

ui::TextInputClient* NativeWidgetMacNSWindowHost::GetTextInputClient() {
  return text_input_host_->GetTextInputClient();
}

void NativeWidgetMacNSWindowHost::SetLayerAndCompositorOpaque(bool opaque) {
  if (layer()) {
    layer()->SetFillsBoundsOpaquely(opaque);
  }
  if (compositor_) {
    compositor_->compositor()->SetBackgroundColor(opaque ? SK_ColorWHITE
                                                         : SK_ColorTRANSPARENT);
  }
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost, remote_cocoa::ApplicationHost::Observer:
void NativeWidgetMacNSWindowHost::OnApplicationHostDestroying(
    remote_cocoa::ApplicationHost* host) {
  // TODO(crbug.com/593238755): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_EQ(host, application_host_);
  application_host_->RemoveObserver(this);
  application_host_ = nullptr;

  // Because the process hosting this window has ended/disconnected, we will
  // never receive the asynchronous window close message from the helper
  // process. We must immediately and synchronously run the window tear-down
  // notifications.
  OnWindowWillClose();
  // Explicitly propagate this message to all children (they are also observers,
  // but may not be destroyed before |this| is destroyed, which would violate
  // tear-down assumptions). This would have been done by the bridge, had it
  // shut down cleanly.
  while (!children_.empty()) {
    children_.front()->OnApplicationHostDestroying(host);
  }
  // Allow the process hosting this window to clean away any window state in its
  // environment before the mojo remote is destroyed and the host process is
  // terminated.
  if (GetNSWindowMojo()) {
    GetNSWindowMojo()->CloseWindowNow();
  }
  OnWindowHasClosed();
}

base::ScopedClosureRunner
NativeWidgetMacNSWindowHost::CreateVideoCaptureLock() {
  ++video_capture_count_;
  if (video_capture_count_ == 1) {
    UpdateCompositorVisibility();
  }
  return base::ScopedClosureRunner(
      base::BindOnce(&NativeWidgetMacNSWindowHost::OnVideoCaptureLockDestroyed,
                     weak_factory_.GetWeakPtr()));
}

void NativeWidgetMacNSWindowHost::OnVideoCaptureLockDestroyed() {
  CHECK_GT(video_capture_count_, 0u);
  --video_capture_count_;
  if (video_capture_count_ == 0) {
    UpdateCompositorVisibility();
  }
}

void NativeWidgetMacNSWindowHost::UpdateCompositorVisibility() {
  if (!compositor_) {
    return;
  }
  const bool notify_window = base::FeatureList::IsEnabled(
      views::features::kNotifyCompositorOfWindowVisibilityOnMacOs);
  const bool notify_space = base::FeatureList::IsEnabled(
      views::features::kNotifyCompositorOfSpaceVisibilityOnMacOs);
  const bool notify_occlusion = base::FeatureList::IsEnabled(
      views::features::kNotifyCompositorOfWindowOcclusionOnMacOs);

  // Space changes and occlusion only toggle `Compositor::SetVisible()` (when
  // `notify_space` / `notify_occlusion` are enabled) rather than hiding the
  // root layer or calling `compositor_->Suspend()`. `SetVisible(false)` already
  // stops frame production in cc and tells Viz to release backbuffers, without
  // acquiring an indefinite `ui::CompositorLock` or altering behavior when the
  // features are disabled. Occlusion is debounced before it gets here (see
  // `OnWindowOcclusionChanged()`).
  const bool layer_visible = is_visible_ || video_capture_count_ > 0;
  const bool was_layer_visible = layer()->visible();
  const bool was_compositor_visible = compositor_->compositor()->IsVisible();
  layer()->SetVisible(layer_visible);

  const bool is_headless = display::Screen::Get()->IsHeadless();
  if (!is_headless && (notify_window || notify_space || notify_occlusion)) {
    // Note: AppKit sets `-[NSWindow isOnActiveSpace]` to NO when a window is
    // hidden (`orderOut:`) or minimized (`miniaturize:`), so `notify_space`
    // also hides the compositor on window hide/minimize even if `notify_window`
    // is false.
    const bool window_visible = !notify_window || is_visible_;
    const bool space_visible = !notify_space || is_on_active_space_;
    // TODO(crbug.com/560122536): Window capture (ScreenCaptureKit / CGWindow)
    // doesn't take a video capture lock on Mac, so the browser UI of an
    // occluded window freezes in a window capture stream.
    const bool occlusion_visible = !notify_occlusion || !is_occluded_;
    const bool should_be_visible =
        (window_visible && space_visible && occlusion_visible) ||
        video_capture_count_ > 0;
    if (should_be_visible != was_compositor_visible) {
      compositor_->compositor()->SetVisible(should_be_visible);
    }
  }

  if (layer_visible) {
    compositor_->Unsuspend();
    if (compositor_->compositor()->IsVisible() &&
        (!was_layer_visible || !was_compositor_visible)) {
      layer()->SchedulePaint(layer()->bounds());
    }
  } else {
    if (!is_headless) {
      compositor_->Suspend();
    }
  }
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost,
// remote_cocoa::mojom::NativeWidgetNSWindowHost:

void NativeWidgetMacNSWindowHost::OnVisibilityChanged(bool window_visible) {
  TRACE_EVENT("ui", __PRETTY_FUNCTION__, "window_visible", window_visible);
  if (is_visible_ == window_visible) {
    return;
  }
  const bool was_visible_on_screen = IsVisibleOnScreen();
  is_visible_ = window_visible;
  // On hide, cancel a pending hide; occluded reports are ignored while hidden
  // (see OnWindowOcclusionChanged()), while an already-applied state is kept.
  // Becoming visible (show, restore from minimize) invalidates any occlusion
  // state computed while the window was hidden; WindowOcclusionCheckerMac will
  // report the current state on its next update pass.
  occlusion_hide_timer_.Stop();
  if (window_visible) {
    ResetOcclusion(/*update_compositor=*/false);
  }
  UpdateCompositorVisibility();

  Widget* widget = GetWidget();
  if (!widget) {
    return;
  }

  widget->OnNativeWidgetVisibilityChanged(window_visible);

  if (was_visible_on_screen != IsVisibleOnScreen()) {
    widget->OnNativeWidgetVisibilityOnScreenChanged(IsVisibleOnScreen());
  }
}

void NativeWidgetMacNSWindowHost::OnSpaceActivationChanged(
    bool is_on_active_space) {
  TRACE_EVENT("ui", __PRETTY_FUNCTION__);
  if (is_on_active_space_ == is_on_active_space) {
    return;
  }
  const bool was_visible_on_screen = IsVisibleOnScreen();
  is_on_active_space_ = is_on_active_space;
  const bool is_visible_on_screen = IsVisibleOnScreen();

  UpdateCompositorVisibility();

  if (Widget* widget = GetWidget()) {
    if (was_visible_on_screen != is_visible_on_screen) {
      widget->OnNativeWidgetVisibilityOnScreenChanged(is_visible_on_screen);
    }
  }
}

void NativeWidgetMacNSWindowHost::OnWindowOcclusionChanged(bool occluded) {
  // Note: WindowOcclusionCheckerMac sends `occluded = true` on every update
  // pass while the window is occluded, so redundant `true` calls are expected
  // here.
  if (!base::FeatureList::IsEnabled(
          views::features::kNotifyCompositorOfWindowOcclusionOnMacOs)) {
    return;
  }
  if (!occluded) {
    ResetOcclusion(/*update_compositor=*/true);
    return;
  }
  // Ignore occluded reports while the window is hidden (e.g. minimized windows
  // are reported as occluded on every pass): window visibility already covers
  // that case. Becoming visible resets the state, and the checker's next pass
  // reports it again if the window is still covered.
  if (!is_visible_) {
    return;
  }
  if (is_occluded_ || occlusion_hide_timer_.IsRunning()) {
    return;
  }
  TRACE_EVENT("ui", "NativeWidgetMacNSWindowHost::StartOcclusionHideTimer");
  // The hide delay should stay longer than the delay WebContentsViewCocoa uses
  // before marking web contents occluded (`kOcclusionUpdateDelayInSeconds`,
  // 1s), with some margin since the two timers are independent. Renderers then
  // stop producing frames before the display stops drawing: otherwise their
  // frames are wasted, and tiles from the last drawn frame are not returned to
  // the renderer until the next draw.
  constexpr base::TimeDelta kOcclusionHideDelay = base::Milliseconds(1500);
  // Unretained is safe because `this` owns the timer.
  occlusion_hide_timer_.Start(
      FROM_HERE, kOcclusionHideDelay,
      base::BindOnce(&NativeWidgetMacNSWindowHost::ApplyOcclusion,
                     base::Unretained(this)));
}

void NativeWidgetMacNSWindowHost::ApplyOcclusion() {
  TRACE_EVENT("ui", __PRETTY_FUNCTION__);
  is_occluded_ = true;
  UpdateCompositorVisibility();
}

void NativeWidgetMacNSWindowHost::ResetOcclusion(bool update_compositor) {
  occlusion_hide_timer_.Stop();
  if (!is_occluded_) {
    return;
  }
  TRACE_EVENT("ui", __PRETTY_FUNCTION__);
  is_occluded_ = false;
  if (update_compositor) {
    UpdateCompositorVisibility();
  }
}

void NativeWidgetMacNSWindowHost::OnWindowNativeThemeChanged() {
  if (base::FeatureList::IsEnabled(::features::kThemeChangeOptimization)) {
    if (Widget* widget = GetWidget()) {
      widget->ResetLastColorProviderKey();
      widget->ScheduleThemeChanged();
    }
  } else {
    ui::NativeTheme::GetInstanceForNativeUi()->NotifyOnNativeThemeUpdated();
  }
}

void NativeWidgetMacNSWindowHost::OnScrollEvent(
    std::unique_ptr<ui::Event> event) {
  if (root_view_) {
    root_view_->GetWidget()->OnScrollEvent(event->AsScrollEvent());
  }
}

void NativeWidgetMacNSWindowHost::OnMouseEvent(
    std::unique_ptr<ui::Event> event) {
  if (!root_view_) {
    return;
  }
  ui::MouseEvent* mouse_event = event->AsMouseEvent();
  if (scoped_cg_window_id_) {
    scoped_cg_window_id_->OnMouseMoved(mouse_event->location_f(),
                                       window_bounds_in_screen_.size());
  }
  root_view_->GetWidget()->OnMouseEvent(mouse_event);
  // Note that |this| may be destroyed by the above call to OnMouseEvent.
  // https://crbug.com/1193454
}

void NativeWidgetMacNSWindowHost::OnGestureEvent(
    std::unique_ptr<ui::Event> event) {
  if (root_view_) {
    root_view_->GetWidget()->OnGestureEvent(event->AsGestureEvent());
  }
}

bool NativeWidgetMacNSWindowHost::DispatchKeyEventRemote(
    std::unique_ptr<ui::Event> event,
    bool* event_handled) {
  DispatchKeyEvent(event->AsKeyEvent());
  *event_handled = event->handled();
  return true;
}

bool NativeWidgetMacNSWindowHost::DispatchKeyEventToMenuControllerRemote(
    std::unique_ptr<ui::Event> event,
    bool* event_swallowed,
    bool* event_handled) {
  *event_swallowed = DispatchKeyEventToMenuController(event->AsKeyEvent());
  *event_handled = event->handled();
  return true;
}

bool NativeWidgetMacNSWindowHost::DispatchMonitorEvent(
    std::unique_ptr<ui::Event> event,
    bool target_is_this_window,
    bool* event_handled) {
  // The calls to NativeWidgetMacEventMonitorOnEvent can add or remove monitors,
  // so take a snapshot of `event_monitors_` before making any calls.
  auto event_monitors_snapshot = event_monitors_;

  // The calls to NativeWidgetMacEventMonitorOnEvent can delete `this`. Use
  // `weak_this` to detect that.
  auto weak_this = weak_factory_.GetWeakPtr();

  *event_handled = false;
  for (NativeWidgetMacEventMonitor* event_monitor : event_monitors_snapshot) {
    // Ensure `event_monitor` was not removed from `event_monitors_` by a
    // previous call to NativeWidgetMacEventMonitorOnEvent.
    if (!std::ranges::contains(event_monitors_, event_monitor)) {
      continue;
    }
    event_monitor->client_->NativeWidgetMacEventMonitorOnEvent(
        event.get(), target_is_this_window, event_handled);
    if (!weak_this) {
      return true;
    }
  }
  return true;
}

bool NativeWidgetMacNSWindowHost::GetHasMenuController(
    bool* has_menu_controller) {
  if (!root_view_) {
    *has_menu_controller = false;
    return true;
  }
  MenuController* menu_controller =
      MenuController::GetForOwnerWidget(root_view_->GetWidget());
  *has_menu_controller = menu_controller &&
                         // The editable combobox menu does not swallow keys.
                         !menu_controller->IsEditableCombobox();
  return true;
}

void NativeWidgetMacNSWindowHost::OnViewSizeChanged(const gfx::Size& new_size) {
  if (root_view_) {
    root_view_->SetSize(new_size);
  }
}

bool NativeWidgetMacNSWindowHost::GetSheetOffsetY(int32_t* offset_y) {
  *offset_y = native_widget_mac_->SheetOffsetY();
  return true;
}

void NativeWidgetMacNSWindowHost::SetKeyboardAccessible(bool enabled) {
  if (!root_view_) {
    return;
  }
  views::FocusManager* focus_manager =
      root_view_->GetWidget()->GetFocusManager();
  if (focus_manager) {
    focus_manager->SetKeyboardAccessible(enabled);
  }
}

void NativeWidgetMacNSWindowHost::OnIsFirstResponderChanged(
    bool is_first_responder) {
  if (!root_view_) {
    return;
  }
  accessibility_focus_overrider_.SetViewIsFirstResponder(is_first_responder);

  FocusManager* focus_manager = root_view_->GetWidget()->GetFocusManager();
  if (focus_manager->IsSettingFocusedView()) {
    // This first responder change is not initiated by the os,
    // but by the focus change within the browser (e.g. tab switch),
    // so skip setting the focus.
    return;
  }

  if (is_first_responder) {
    // If the window isn't key, this first responder change wasn't initiated by
    // the user (clicks make the window key first), e.g. it came from
    // FocusManager::ClearNativeFocus() during a tab switch. Restoring focus now
    // would activate the window (see FocusManager::SetFocusedViewWithReason()),
    // so defer it until the window becomes key, which restores focus anyway.
    if (!IsWindowKey() &&
        base::FeatureList::IsEnabled(
            views::features::kMacActivateWidgetOnFocusRequest)) {
      return;
    }
    focus_manager->RestoreFocusedView();
  } else {
    // Do not call ClearNativeFocus because that will re-make the
    // BridgedNativeWidget first responder (and this is called to indicate that
    // it is no longer first responder).
    focus_manager->StoreFocusedView(false /* clear_native_focus */);
  }
}

void NativeWidgetMacNSWindowHost::OnMouseCaptureActiveChanged(bool is_active) {
  CHECK_NE(is_mouse_capture_active_, is_active, base::NotFatalUntil::M163);
  is_mouse_capture_active_ = is_active;
  if (!is_mouse_capture_active_ && GetWidget()) {
    GetWidget()->OnMouseCaptureLost();
  }
}

bool NativeWidgetMacNSWindowHost::GetHitTestResult(
    const gfx::Point& location_in_content,
    remote_cocoa::mojom::HitTestResult* hit_test_result) {
  if (!root_view_) {
    return false;
  }
  int component =
      root_view_->GetWidget()->GetNonClientComponent(location_in_content);
  if (component == HTCAPTION) {
    *hit_test_result = remote_cocoa::mojom::HitTestResult::kDraggableBackground;
    return true;
  }

  views::View* target_view =
      root_view_->GetEventHandlerForPoint(location_in_content);

  if (!target_view) {
    // No View is under this location. This means the event is likely in
    // a non-client area like the resize handles or native title bar.
    *hit_test_result = remote_cocoa::mojom::HitTestResult::kOther;
    return true;
  }

  // If `target_view` is a NativeViewHost, an embedded child NSView (e.g.
  // a WebView) is at this location. The event needs to be sent to that NSView
  // directly. It will eventually handled by the owner of that NSView, e.g.
  // RenderWidgetHostViewCocoa.
  if (views::IsViewClass<views::NativeViewHost>(target_view)) {
    if (target_view->GetProperty(kIsBlockedByModalKey)) {
      *hit_test_result = remote_cocoa::mojom::HitTestResult::kBlockedSubView;
    } else {
      *hit_test_result = remote_cocoa::mojom::HitTestResult::kSubView;
    }
    return true;
  }

  *hit_test_result = remote_cocoa::mojom::HitTestResult::kRootView;
  return true;
}

void NativeWidgetMacNSWindowHost::GetWordAt(
    const gfx::Point& location_in_content,
    bool* found_word,
    gfx::DecoratedText* decorated_word,
    gfx::Point* baseline_point) {
  *found_word = false;
  if (!root_view_) {
    return;
  }
  views::View* target =
      root_view_->GetEventHandlerForPoint(location_in_content);
  if (!target) {
    return;
  }

  views::WordLookupClient* word_lookup_client = target->GetWordLookupClient();
  if (!word_lookup_client) {
    return;
  }

  gfx::Point location_in_target = location_in_content;
  views::View::ConvertPointToTarget(root_view_, target, &location_in_target);
  gfx::Rect rect;
  if (!word_lookup_client->GetWordLookupDataAtPoint(location_in_target,
                                                    decorated_word, &rect)) {
    return;
  }

  // We only care about the baseline of the glyph, not the space it occupies.
  *baseline_point = rect.origin();
  // Convert |baselinePoint| to the coordinate system of |root_view_|.
  views::View::ConvertPointToTarget(target, root_view_, baseline_point);
  *found_word = true;
}

bool NativeWidgetMacNSWindowHost::GetWidgetIsModal(bool* widget_is_modal) {
  if (Widget* widget = GetWidget()) {
    *widget_is_modal = widget->IsModal();
  }
  return true;
}

bool NativeWidgetMacNSWindowHost::GetIsFocusedViewTextual(bool* is_textual) {
  views::FocusManager* focus_manager =
      root_view_ ? root_view_->GetWidget()->GetFocusManager() : nullptr;
  *is_textual = focus_manager && focus_manager->GetFocusedView() &&
                IsViewClass<views::Label>(focus_manager->GetFocusedView());
  return true;
}

void NativeWidgetMacNSWindowHost::OnWindowGeometryChanged(
    const gfx::Rect& new_window_bounds_in_screen,
    const gfx::Rect& new_content_bounds_in_screen) {
  UpdateLocalWindowFrame(new_window_bounds_in_screen);

  bool window_has_moved =
      new_window_bounds_in_screen.origin() != window_bounds_in_screen_.origin();
  bool content_has_resized =
      new_content_bounds_in_screen.size() != content_bounds_in_screen_.size();

  window_bounds_in_screen_ = new_window_bounds_in_screen;
  content_bounds_in_screen_ = new_content_bounds_in_screen;

  Widget* widget = GetWidget();
  auto weak_this = weak_factory_.GetWeakPtr();

  // Notify size changed first to prevent running OnNativeWidgetMove callbacks
  // with outdated size.
  // Note we can't use new_window_bounds_in_screen.size(), since it includes the
  // titlebar for the purposes of detecting a window move.
  if (content_has_resized && widget) {
    widget->OnNativeWidgetSizeChanged(content_bounds_in_screen_.size());

    // Update the compositor surface and layer size.
    UpdateCompositorProperties();
  }

  // Changing the size may destroy this.
  if (!weak_this) {
    return;
  }

  widget = GetWidget();
  // When a window grows vertically, the AppKit origin changes, but as far as
  // toolkit-views is concerned, the window hasn't moved. Suppress these.
  if (window_has_moved && widget) {
    widget->OnNativeWidgetMove();
  }
}

void NativeWidgetMacNSWindowHost::OnWindowWillMove() {
  native_widget_mac_->OnWindowWillMove();
}

void NativeWidgetMacNSWindowHost::OnWindowDidEndMove() {
  native_widget_mac_->OnWindowDidEndMove();
}

void NativeWidgetMacNSWindowHost::OnWindowWillStartLiveResize() {
  native_widget_mac_->OnWindowWillStartLiveResize();
}

void NativeWidgetMacNSWindowHost::OnWindowDidEndLiveResize() {
  native_widget_mac_->OnWindowDidEndLiveResize();
}

void NativeWidgetMacNSWindowHost::OnWindowFullscreenTransitionStart(
    bool target_fullscreen_state) {
  target_fullscreen_state_ = target_fullscreen_state;
  in_fullscreen_transition_ = true;

  // If going into fullscreen, store an answer for GetRestoredBounds().
  if (target_fullscreen_state) {
    window_bounds_before_fullscreen_ = window_bounds_in_screen_;
  }

  // Notify that fullscreen state is changing.
  native_widget_mac_->OnWindowFullscreenTransitionStart();
}

void NativeWidgetMacNSWindowHost::OnWindowFullscreenTransitionComplete(
    bool actual_fullscreen_state) {
  in_fullscreen_transition_ = false;

  // `target_fullscreen_state_` might be different from
  // `actual_fullscreen_state` if the window failed to enter or exit fullscreen.
  target_fullscreen_state_ = actual_fullscreen_state;

  // Notify that fullscreen state has changed.
  native_widget_mac_->OnWindowFullscreenTransitionComplete();

  // Ensure constraints are re-applied when completing a transition.
  native_widget_mac_->OnSizeConstraintsChanged();

  ui::NSWindowFullscreenNotificationWaiter::NotifyFullscreenTransitionComplete(
      native_widget_mac_->GetNativeWindow(), actual_fullscreen_state);

  if (Widget* widget = GetWidget()) {
    widget->OnNativeWidgetWindowShowStateChanged();
  }
}

void NativeWidgetMacNSWindowHost::OnWindowMiniaturizedChanged(
    bool miniaturized) {
  if (is_miniaturized_ == miniaturized) {
    return;
  }
  is_miniaturized_ = miniaturized;
  if (Widget* widget = GetWidget()) {
    widget->OnNativeWidgetWindowShowStateChanged();
  }
}

void NativeWidgetMacNSWindowHost::OnWindowZoomedChanged(bool zoomed) {
  if (is_zoomed_ == zoomed) {
    return;
  }
  is_zoomed_ = zoomed;
  if (Widget* widget = GetWidget()) {
    widget->OnNativeWidgetWindowShowStateChanged();
  }
}

void NativeWidgetMacNSWindowHost::OnVisibleOnAllWorkspacesChanged(
    bool visible) {
  if (is_visible_on_all_workspaces_ == visible) {
    return;
  }
  is_visible_on_all_workspaces_ = visible;
  if (Widget* widget = GetWidget()) {
    widget->OnNativeWidgetWorkspaceChanged();
  }
}

void NativeWidgetMacNSWindowHost::OnWindowDisplayChanged(
    const display::Display& new_display) {
  display_ = new_display;
  if (!compositor_) {
    return;
  }
  // Mac device scale factor is always an integer so the result here is an
  // integer pixel size.
  gfx::Size content_bounds_in_pixels =
      gfx::ToRoundedSize(gfx::ConvertSizeToPixels(
          content_bounds_in_screen_.size(), display_.device_scale_factor()));
  compositor_->UpdateSurface(
      content_bounds_in_pixels, display_.device_scale_factor(),
      display_.GetColorSpaces(), display_.id(), display_.display_frequency());
}

void NativeWidgetMacNSWindowHost::OnWindowWillClose() {
  if (window_will_close_called_) {
    return;
  }
  window_will_close_called_ = true;

  Widget* widget = GetWidget();
  if (widget && widget->widget_delegate() &&
      widget->widget_delegate()->AsDialogDelegate()) {
    widget->widget_delegate()->AsDialogDelegate()->RemoveObserver(this);
  }
  native_widget_mac_->WindowDestroying();
  // Remove |this| from the parent's list of children.
  SetParent(nullptr);
}

void NativeWidgetMacNSWindowHost::OnWindowHasClosed() {
  // OnWindowHasClosed will be called only after all child windows have had
  // OnWindowWillClose called on them.
  CHECK(children_.empty(), base::NotFatalUntil::M163);
  native_widget_mac_->WindowDestroyed();
}

void NativeWidgetMacNSWindowHost::OnWindowKeyStatusChanged(
    bool is_key,
    bool is_content_first_responder,
    bool full_keyboard_access_enabled) {
  if (WidgetActivationDelegate::Get()) {
    // Do not propagate the native activation state.
    return;
  }

  // We need `setRemoteUIApp` to YES to support some accessibility
  // features on out-of-process remote cocoa windows like those used
  // for PWAs. However this breaks accessibility on in-process windows,
  // so set it back to NO when a local window gains focus. See
  // https://crbug.com/41485830.
  if (is_key && ::features::IsAccessibilityRemoteUIAppEnabled()) {
    [NSAccessibilityRemoteUIElement setRemoteUIApp:!!application_host_];
  }
  // Explicitly set the keyboard accessibility state on regaining key
  // window status.
  if (is_key && is_content_first_responder) {
    SetKeyboardAccessible(full_keyboard_access_enabled);
  }
  accessibility_focus_overrider_.SetWindowIsKey(is_key);
  is_window_key_ = is_key;
  native_widget_mac_->OnWindowKeyStatusChanged(is_key,
                                               is_content_first_responder);
}

void NativeWidgetMacNSWindowHost::OnSheetModalShown() {
  if (Widget* widget = GetWidget()) {
    widget->OnWindowModalVisibilityChanged(true);
  }
}

void NativeWidgetMacNSWindowHost::OnSheetModalClosed() {
  if (Widget* widget = GetWidget()) {
    widget->OnWindowModalVisibilityChanged(false);
  }
}

void NativeWidgetMacNSWindowHost::OnWindowStateRestorationDataChanged(
    const std::vector<uint8_t>& data) {
  state_restoration_data_ = data;
  if (Widget* widget = GetWidget()) {
    widget->OnNativeWidgetWorkspaceChanged();
  }
}

void NativeWidgetMacNSWindowHost::OnImmersiveFullscreenToolbarRevealChanged(
    bool is_revealed) {
  if (immersive_mode_reveal_client_) {
    immersive_mode_reveal_client_->OnImmersiveModeToolbarRevealChanged(
        is_revealed);
  }
}

void NativeWidgetMacNSWindowHost::OnImmersiveFullscreenMenuBarRevealChanged(
    double reveal_amount) {
  if (immersive_mode_reveal_client_) {
    immersive_mode_reveal_client_->OnImmersiveModeMenuBarRevealChanged(
        reveal_amount);
  }
}

void NativeWidgetMacNSWindowHost::OnAutohidingMenuBarHeightChanged(
    int menu_bar_height) {
  if (immersive_mode_reveal_client_) {
    immersive_mode_reveal_client_->OnAutohidingMenuBarHeightChanged(
        menu_bar_height);
  }
}

void NativeWidgetMacNSWindowHost::OnImmersiveFullscreenTitlebarFrameChanged(
    const gfx::Rect& frame) {
  // The frame is in the content view's coordinates, which are the same as the
  // root view's coordinates.
  if (immersive_mode_reveal_client_) {
    immersive_mode_reveal_client_->OnImmersiveModeTitlebarFrameChanged(frame);
  }
}

void NativeWidgetMacNSWindowHost::DoDialogButtonAction(
    ui::mojom::DialogButton button) {
  if (!root_view_) {
    return;
  }
  views::DialogDelegate* dialog =
      root_view_->GetWidget()->widget_delegate()->AsDialogDelegate();
  CHECK(dialog, base::NotFatalUntil::M163);
  if (button == ui::mojom::DialogButton::kOk) {
    dialog->AcceptDialog();
  } else {
    CHECK_EQ(button, ui::mojom::DialogButton::kCancel,
             base::NotFatalUntil::M163);
    dialog->CancelDialog();
  }
}

bool NativeWidgetMacNSWindowHost::GetDialogButtonInfo(
    ui::mojom::DialogButton button,
    bool* button_exists,
    std::u16string* button_label,
    bool* is_button_enabled,
    bool* is_button_default) {
  *button_exists = false;
  views::DialogDelegate* dialog =
      root_view_
          ? root_view_->GetWidget()->widget_delegate()->AsDialogDelegate()
          : nullptr;
  if (!dialog || !(dialog->buttons() & static_cast<int>(button))) {
    return true;
  }
  *button_exists = true;
  *button_label = dialog->GetDialogButtonLabel(button);
  *is_button_enabled = dialog->IsDialogButtonEnabled(button);
  *is_button_default =
      static_cast<int>(button) == dialog->GetDefaultDialogButton();
  return true;
}

bool NativeWidgetMacNSWindowHost::GetDoDialogButtonsExist(bool* buttons_exist) {
  views::DialogDelegate* dialog =
      root_view_
          ? root_view_->GetWidget()->widget_delegate()->AsDialogDelegate()
          : nullptr;
  *buttons_exist = dialog && dialog->buttons();
  return true;
}

bool NativeWidgetMacNSWindowHost::GetShouldShowWindowTitle(
    bool* should_show_window_title) {
  *should_show_window_title =
      root_view_
          ? root_view_->GetWidget()->widget_delegate()->ShouldShowWindowTitle()
          : true;
  return true;
}

bool NativeWidgetMacNSWindowHost::GetCanWindowBecomeKey(
    bool* can_window_become_key) {
  *can_window_become_key =
      root_view_ ? root_view_->GetWidget()->CanActivate() : false;
  return true;
}

bool NativeWidgetMacNSWindowHost::GetAlwaysRenderWindowAsKey(
    bool* always_render_as_key) {
  *always_render_as_key =
      root_view_ ? root_view_->GetWidget()->ShouldPaintAsActive() : false;
  return true;
}

bool NativeWidgetMacNSWindowHost::OnWindowCloseRequested(
    bool* can_window_close) {
  *can_window_close = true;
  views::NonClientView* non_client_view =
      root_view_ ? root_view_->GetWidget()->non_client_view() : nullptr;
  if (non_client_view) {
    *can_window_close = non_client_view->OnWindowCloseRequested() ==
                        CloseRequestResult::kCanClose;
  }
  return true;
}

bool NativeWidgetMacNSWindowHost::GetWindowFrameTitlebarHeight(
    bool* override_titlebar_height,
    float* titlebar_height) {
  native_widget_mac_->GetWindowFrameTitlebarHeight(override_titlebar_height,
                                                   titlebar_height);
  return true;
}

void NativeWidgetMacNSWindowHost::OnFocusWindowToolbar() {
  native_widget_mac_->OnFocusWindowToolbar();
}

void NativeWidgetMacNSWindowHost::SetRemoteAccessibilityTokens(
    const std::vector<uint8_t>& window_token,
    const std::vector<uint8_t>& view_token) {
  remote_window_accessible_ =
      ui::RemoteAccessibility::GetRemoteElementFromToken(window_token);
  remote_view_accessible_ =
      ui::RemoteAccessibility::GetRemoteElementFromToken(view_token);
  [remote_view_accessible_ setWindowUIElement:remote_window_accessible_];
  [remote_view_accessible_ setTopLevelUIElement:remote_window_accessible_];
}

bool NativeWidgetMacNSWindowHost::GetRootViewAccessibilityToken(
    base::ProcessId* pid,
    std::vector<uint8_t>* token) {
  *pid = getpid();
  id element_id = GetNativeViewAccessible();

  if (::features::IsAccessibilityRemoteUIAppEnabled()) {
    pid_t client_pid = [remote_view_accessible_ processIdentifier];
    if ([element_id respondsToSelector:@selector
                    (accessibilitySetPresenterProcessIdentifier:)]) {
      [element_id accessibilitySetPresenterProcessIdentifier:client_pid];
    }
  }

  *token = ui::RemoteAccessibility::GetTokenForLocalElement(element_id);
  return true;
}

bool NativeWidgetMacNSWindowHost::ValidateUserInterfaceItem(
    int32_t command,
    remote_cocoa::mojom::ValidateUserInterfaceItemResultPtr* out_result) {
  *out_result = remote_cocoa::mojom::ValidateUserInterfaceItemResult::New();
  native_widget_mac_->ValidateUserInterfaceItem(command, out_result->get());
  return true;
}

bool NativeWidgetMacNSWindowHost::WillExecuteCommand(
    int32_t command,
    ui::mojom::WindowOpenDisposition window_open_disposition,
    bool is_before_first_responder,
    bool* will_execute) {
  *will_execute = native_widget_mac_->WillExecuteCommand(
      command, window_open_disposition, is_before_first_responder);
  return true;
}

bool NativeWidgetMacNSWindowHost::ExecuteCommand(
    int32_t command,
    ui::mojom::WindowOpenDisposition window_open_disposition,
    bool is_before_first_responder,
    bool* was_executed) {
  *was_executed = native_widget_mac_->ExecuteCommand(
      command, window_open_disposition, is_before_first_responder);
  return true;
}

bool NativeWidgetMacNSWindowHost::HandleAccelerator(
    const ui::Accelerator& accelerator,
    bool require_priority_handler,
    bool* was_handled) {
  *was_handled = false;
  if (Widget* widget = GetWidget()) {
    if (require_priority_handler &&
        !widget->GetFocusManager()->HasPriorityHandler(accelerator)) {
      return true;
    }
    *was_handled = widget->GetFocusManager()->ProcessAccelerator(accelerator);
  }
  return true;
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost,
// remote_cocoa::mojom::NativeWidgetNSWindowHost synchronous callbacks:

void NativeWidgetMacNSWindowHost::GetSheetOffsetY(
    GetSheetOffsetYCallback callback) {
  int32_t offset_y = 0;
  GetSheetOffsetY(&offset_y);
  std::move(callback).Run(offset_y);
}

void NativeWidgetMacNSWindowHost::DispatchKeyEventRemote(
    std::unique_ptr<ui::Event> event,
    DispatchKeyEventRemoteCallback callback) {
  bool event_handled = false;
  DispatchKeyEventRemote(std::move(event), &event_handled);
  std::move(callback).Run(event_handled);
}

void NativeWidgetMacNSWindowHost::DispatchKeyEventToMenuControllerRemote(
    std::unique_ptr<ui::Event> event,
    DispatchKeyEventToMenuControllerRemoteCallback callback) {
  ui::KeyEvent* key_event = event->AsKeyEvent();
  bool event_swallowed = DispatchKeyEventToMenuController(key_event);
  std::move(callback).Run(event_swallowed, key_event->handled());
}

void NativeWidgetMacNSWindowHost::DispatchMonitorEvent(
    std::unique_ptr<ui::Event> event,
    bool target_is_this_window,
    DispatchMonitorEventCallback callback) {
  bool event_handled = false;
  DispatchMonitorEvent(std::move(event), target_is_this_window, &event_handled);
  std::move(callback).Run(event_handled);
}

void NativeWidgetMacNSWindowHost::GetHasMenuController(
    GetHasMenuControllerCallback callback) {
  bool has_menu_controller = false;
  GetHasMenuController(&has_menu_controller);
  std::move(callback).Run(has_menu_controller);
}

void NativeWidgetMacNSWindowHost::GetHitTestResult(
    const gfx::Point& location_in_content,
    GetHitTestResultCallback callback) {
  remote_cocoa::mojom::HitTestResult hit_test_result =
      remote_cocoa::mojom::HitTestResult::kOther;
  GetHitTestResult(location_in_content, &hit_test_result);
  std::move(callback).Run(hit_test_result);
}

void NativeWidgetMacNSWindowHost::GetTooltipTextAt(
    const gfx::Point& location_in_content,
    GetTooltipTextAtCallback callback) {
  std::u16string new_tooltip_text;
  views::View* view =
      root_view_ ? root_view_->GetTooltipHandlerForPoint(location_in_content)
                 : nullptr;
  if (view) {
    gfx::Point view_point = location_in_content;
    views::View::ConvertPointToScreen(root_view_, &view_point);
    views::View::ConvertPointFromScreen(view, &view_point);
    new_tooltip_text = view->GetRenderedTooltipText(view_point);
  }
  std::move(callback).Run(new_tooltip_text);
}

void NativeWidgetMacNSWindowHost::GetIsFocusedViewTextual(
    GetIsFocusedViewTextualCallback callback) {
  bool is_textual = false;
  GetIsFocusedViewTextual(&is_textual);
  std::move(callback).Run(is_textual);
}

void NativeWidgetMacNSWindowHost::GetWidgetIsModal(
    GetWidgetIsModalCallback callback) {
  bool widget_is_modal = false;
  GetWidgetIsModal(&widget_is_modal);
  std::move(callback).Run(widget_is_modal);
}

void NativeWidgetMacNSWindowHost::GetDialogButtonInfo(
    ui::mojom::DialogButton button,
    GetDialogButtonInfoCallback callback) {
  bool exists = false;
  std::u16string label;
  bool is_enabled = false;
  bool is_default = false;
  GetDialogButtonInfo(button, &exists, &label, &is_enabled, &is_default);
  std::move(callback).Run(exists, label, is_enabled, is_default);
}

void NativeWidgetMacNSWindowHost::GetDoDialogButtonsExist(
    GetDoDialogButtonsExistCallback callback) {
  bool buttons_exist = false;
  GetDoDialogButtonsExist(&buttons_exist);
  std::move(callback).Run(buttons_exist);
}

void NativeWidgetMacNSWindowHost::GetShouldShowWindowTitle(
    GetShouldShowWindowTitleCallback callback) {
  bool should_show_window_title = false;
  GetShouldShowWindowTitle(&should_show_window_title);
  std::move(callback).Run(should_show_window_title);
}

void NativeWidgetMacNSWindowHost::GetCanWindowBecomeKey(
    GetCanWindowBecomeKeyCallback callback) {
  bool can_window_become_key = false;
  GetCanWindowBecomeKey(&can_window_become_key);
  std::move(callback).Run(can_window_become_key);
}

void NativeWidgetMacNSWindowHost::GetAlwaysRenderWindowAsKey(
    GetAlwaysRenderWindowAsKeyCallback callback) {
  bool always_render_as_key = false;
  GetAlwaysRenderWindowAsKey(&always_render_as_key);
  std::move(callback).Run(always_render_as_key);
}

void NativeWidgetMacNSWindowHost::OnWindowCloseRequested(
    OnWindowCloseRequestedCallback callback) {
  bool can_window_close = false;
  OnWindowCloseRequested(&can_window_close);
  std::move(callback).Run(can_window_close);
}

void NativeWidgetMacNSWindowHost::GetWindowFrameTitlebarHeight(
    GetWindowFrameTitlebarHeightCallback callback) {
  bool override_titlebar_height = false;
  float titlebar_height = 0;
  GetWindowFrameTitlebarHeight(&override_titlebar_height, &titlebar_height);
  std::move(callback).Run(override_titlebar_height, titlebar_height);
}

void NativeWidgetMacNSWindowHost::GetRootViewAccessibilityToken(
    GetRootViewAccessibilityTokenCallback callback) {
  std::vector<uint8_t> token;
  base::ProcessId pid;
  GetRootViewAccessibilityToken(&pid, &token);
  std::move(callback).Run(pid, token);
}

void NativeWidgetMacNSWindowHost::ValidateUserInterfaceItem(
    int32_t command,
    ValidateUserInterfaceItemCallback callback) {
  remote_cocoa::mojom::ValidateUserInterfaceItemResultPtr result;
  ValidateUserInterfaceItem(command, &result);
  std::move(callback).Run(std::move(result));
}

void NativeWidgetMacNSWindowHost::WillExecuteCommand(
    int32_t command,
    ui::mojom::WindowOpenDisposition window_open_disposition,
    bool is_before_first_responder,
    ExecuteCommandCallback callback) {
  bool will_execute = false;
  WillExecuteCommand(command, window_open_disposition,
                     is_before_first_responder, &will_execute);
  std::move(callback).Run(will_execute);
}

void NativeWidgetMacNSWindowHost::ExecuteCommand(
    int32_t command,
    ui::mojom::WindowOpenDisposition window_open_disposition,
    bool is_before_first_responder,
    ExecuteCommandCallback callback) {
  bool was_executed = false;
  ExecuteCommand(command, window_open_disposition, is_before_first_responder,
                 &was_executed);
  std::move(callback).Run(was_executed);
}

void NativeWidgetMacNSWindowHost::HandleAccelerator(
    const ui::Accelerator& accelerator,
    bool require_priority_handler,
    HandleAcceleratorCallback callback) {
  bool was_handled = false;
  HandleAccelerator(accelerator, require_priority_handler, &was_handled);
  std::move(callback).Run(was_handled);
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost, DialogObserver:

void NativeWidgetMacNSWindowHost::OnDialogChanged() {
  // Note it's only necessary to clear the TouchBar. If the OS needs it again,
  // a new one will be created.
  GetNSWindowMojo()->ClearTouchBar();
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost, AccessibilityFocusOverrider::Client:

id NativeWidgetMacNSWindowHost::GetAccessibilityFocusedUIElement() {
  return [GetNativeViewAccessible() accessibilityFocusedUIElement];
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost, LayerDelegate:

void NativeWidgetMacNSWindowHost::OnPaintLayer(
    const ui::PaintContext& context) {
  if (Widget* widget = GetWidget()) {
    widget->OnNativeWidgetPaint(context);
  }
}

void NativeWidgetMacNSWindowHost::OnDeviceScaleFactorChanged(
    float old_device_scale_factor,
    float new_device_scale_factor) {
  if (Widget* widget = GetWidget()) {
    widget->DeviceScaleFactorChanged(old_device_scale_factor,
                                     new_device_scale_factor);
  }
}

void NativeWidgetMacNSWindowHost::UpdateVisualState() {
  if (Widget* widget = GetWidget()) {
    widget->LayoutRootViewIfNecessary();
  }
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost, AcceleratedWidgetMac:

void NativeWidgetMacNSWindowHost::AcceleratedWidgetCALayerParamsUpdated(
    gfx::CALayerParams ca_layer_params) {
  GetNSWindowMojo()->SetCALayerParams(std::move(ca_layer_params));
}

////////////////////////////////////////////////////////////////////////////////
// NativeWidgetMacNSWindowHost, ViewObserver:

void NativeWidgetMacNSWindowHost::OnViewIsDeleting(View* observed_view) {
  CHECK_EQ(observed_view, root_view_);
  DropRootViewReferences();
}

}  // namespace views
