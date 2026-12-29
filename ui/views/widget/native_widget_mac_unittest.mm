// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ui/views/widget/native_widget_mac.h"

#import <Cocoa/Cocoa.h>

#include <cstdint>
#include <limits>
#include <vector>

#import "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/mac/mac_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#import "components/remote_cocoa/app_shim/bridged_content_view.h"
#include "components/remote_cocoa/app_shim/features.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_nswindow.h"
#import "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#import "components/remote_cocoa/app_shim/window_occlusion_checker_mac.h"
#include "components/remote_cocoa/common/native_widget_ns_window.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#import "ui/base/cocoa/constrained_window/constrained_window_animation.h"
#import "ui/base/cocoa/tool_tip_base_view.h"
#import "ui/base/cocoa/window_size_constants.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#import "ui/base/test/scoped_fake_full_keyboard_access.h"
#import "ui/base/test/windowed_nsnotification_observer.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/recyclable_compositor_mac.h"
#include "ui/display/screen.h"
#import "ui/events/test/cocoa_test_event_utils.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#import "ui/gfx/mac/coordinate_conversion.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/native_theme_observer.h"
#include "ui/native_theme/os_settings_provider_mac.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/cocoa/immersive_mode_reveal_client.h"
#include "ui/views/cocoa/native_widget_mac_event_monitor.h"
#include "ui/views/cocoa/native_widget_mac_ns_window_host.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/focus/native_view_focus_manager.h"
#include "ui/views/test/focus_manager_test.h"
#include "ui/views/test/native_widget_factory.h"
#include "ui/views/test/test_widget_observer.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/native_widget_mac.h"
#include "ui/views/widget/native_widget_private.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_delegate.h"

namespace {
// "{}" in base64encode, to create some dummy restoration data.
const std::string kDummyWindowRestorationData = "e30=";

class WidgetModalVisibilityObserver : public views::WidgetObserver {
 public:
  MOCK_METHOD(void,
              OnWidgetWindowModalVisibilityChanged,
              (views::Widget*, bool),
              (override));
};
}  // namespace

// Donates an implementation of -[NSAnimation stopAnimation] which calls the
// original implementation, then quits a nested run loop.
@interface TestStopAnimationWaiter : NSObject
@end

// Donates an implementation of -[NSAnimation startAnimation] which does
// nothing, so that the animation never advances.
@interface TestStalledAnimation : NSObject
@end

@interface ConstrainedWindowAnimationBase (TestingAPI)
- (void)setWindowStateForEnd;
@end

// Test NSWindow that provides hooks via method overrides to verify behavior.
@interface NativeWidgetMacTestWindow : NativeWidgetMacNSWindow
@property(readonly, nonatomic) int invalidateShadowCount;
@property(readonly, nonatomic) int setStyleMaskCount;
@property(assign, nonatomic) BOOL fakeOnInactiveSpace;
@property(assign, nonatomic) BOOL fakeOcclusionStateVisible;
@property(assign, nonatomic) BOOL fakeAncestorsUpdateCursorWhileKey;
@property(assign, nonatomic) bool* deallocFlag;
@end

// Used to mock BridgedContentView so that calls to drawRect: can be
// intercepted.
@interface MockBridgedView : NSView {
 @private
  // Number of times -[NSView drawRect:] has been called.
  NSUInteger _drawRectCount;

  // The dirtyRect parameter passed to last invocation of drawRect:.
  NSRect _lastDirtyRect;
}

@property(assign, nonatomic) NSUInteger drawRectCount;
@property(assign, nonatomic) NSRect lastDirtyRect;
@end

@interface FocusableTestNSView : NSView
@end

namespace views::test {

// NativeWidgetNSWindowBridge friend to access private members.
class BridgedNativeWidgetTestApi {
 public:
  explicit BridgedNativeWidgetTestApi(NSWindow* window)
      : bridge_(*NativeWidgetMacNSWindowHost::GetFromNativeWindow(
                     gfx::NativeWindow(window))
                     ->GetInProcessNSWindowBridge()) {}

  explicit BridgedNativeWidgetTestApi(Widget* widget)
      : BridgedNativeWidgetTestApi(
            widget->GetNativeWindow().GetNativeNSWindow()) {}

  BridgedNativeWidgetTestApi(const BridgedNativeWidgetTestApi&) = delete;
  BridgedNativeWidgetTestApi& operator=(const BridgedNativeWidgetTestApi&) =
      delete;

  // Simulate a frame swap from the compositor.
  void SimulateFrameSwap(const gfx::Size& size) {
    const float kScaleFactor = 1.0f;
    gfx::CALayerParams ca_layer_params;
    ca_layer_params.ca_context_id = 123u;
    ca_layer_params.pixel_size = size;
    ca_layer_params.scale_factor = kScaleFactor;
    bridge_->SetCALayerParams(std::move(ca_layer_params));
  }

  NSAnimation* show_animation() {
    return base::apple::ObjCCastStrict<NSAnimation>(bridge_->show_animation_);
  }

  bool HasWindowRestorationData() {
    return bridge_->HasWindowRestorationData();
  }

  void CheckAndNotifyAllWorkspacesStateChanged() {
    bridge_->CheckAndNotifyAllWorkspacesStateChanged();
  }

  void OnSystemColorsChanged() { bridge_->OnSystemColorsChanged(); }

  remote_cocoa::NativeWidgetNSWindowBridge* bridge() { return &*bridge_; }
  void set_wants_to_be_visible(bool visible) {
    bridge_->wants_to_be_visible_ = visible;
  }

  void SetCaptureExclusionApplier(
      base::RepeatingCallback<void(NSWindow*, bool)> applier) {
    bridge_->capture_exclusion_applier_for_testing_ = std::move(applier);
  }

  static std::unique_ptr<remote_cocoa::NativeWidgetNSWindowBridge>
  TakeInProcessBridge(NativeWidgetMacNSWindowHost* host) {
    return std::move(host->in_process_ns_window_bridge_);
  }

  static void RestoreInProcessBridge(
      NativeWidgetMacNSWindowHost* host,
      std::unique_ptr<remote_cocoa::NativeWidgetNSWindowBridge> bridge) {
    host->in_process_ns_window_bridge_ = std::move(bridge);
  }

 private:
  const raw_ref<remote_cocoa::NativeWidgetNSWindowBridge> bridge_;
};

// Custom native_widget to create a NativeWidgetMacTestWindow.
class TestWindowNativeWidgetMac : public NativeWidgetMac {
 public:
  explicit TestWindowNativeWidgetMac(Widget* delegate)
      : NativeWidgetMac(delegate) {}

  TestWindowNativeWidgetMac(const TestWindowNativeWidgetMac&) = delete;
  TestWindowNativeWidgetMac& operator=(const TestWindowNativeWidgetMac&) =
      delete;

 protected:
  // NativeWidgetMac:
  void PopulateCreateWindowParams(
      const views::Widget::InitParams& widget_params,
      remote_cocoa::mojom::CreateWindowParams* params) override {
    params->style_mask = NSWindowStyleMaskBorderless;
    if (widget_params.type == Widget::InitParams::TYPE_WINDOW) {
      params->style_mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                           NSWindowStyleMaskMiniaturizable |
                           NSWindowStyleMaskResizable;
    }
  }
  void CreateInProcessNSWindow(
      const remote_cocoa::mojom::CreateWindowParams* params) override {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacTestWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:params->style_mask
                    backing:NSBackingStoreBuffered
                      defer:NO];
    GetNSWindowHost()->CreateInProcessNSWindowBridge(window);
  }
};

class BrowserWindowNativeWidgetMac : public NativeWidgetMac {
 public:
  explicit BrowserWindowNativeWidgetMac(Widget* delegate)
      : NativeWidgetMac(delegate) {}

  BrowserWindowNativeWidgetMac(const BrowserWindowNativeWidgetMac&) = delete;
  BrowserWindowNativeWidgetMac& operator=(const BrowserWindowNativeWidgetMac&) =
      delete;

 protected:
  void PopulateCreateWindowParams(
      const Widget::InitParams& widget_params,
      remote_cocoa::mojom::CreateWindowParams* params) override {
    NativeWidgetMac::PopulateCreateWindowParams(widget_params, params);
    params->window_class = remote_cocoa::mojom::WindowClass::kBrowser;
  }
};

// Tests for parts of NativeWidgetMac not covered by NativeWidgetNSWindowBridge,
// which need access to Cocoa APIs.
class NativeWidgetMacTest : public WidgetTest {
 public:
  NativeWidgetMacTest() = default;

  NativeWidgetMacTest(const NativeWidgetMacTest&) = delete;
  NativeWidgetMacTest& operator=(const NativeWidgetMacTest&) = delete;

  // TODO(ellyjones): Once DialogDelegate::CreateDialogWidget can accept a
  // unique_ptr, return unique_ptr here.
  static DialogDelegateView* MakeModalDialog(ui::mojom::ModalType modal_type) {
    auto dialog = std::make_unique<DialogDelegateView>(
        DialogDelegateView::CreatePassKey());
    dialog->SetModalType(modal_type);
    return dialog.release();
  }

  // Waits for the widget's minimized state to match `minimized`.
  static void WaitForMinimized(Widget* widget, bool minimized = true) {
    views::test::PropertyWaiter waiter(
        base::BindRepeating(&Widget::IsMinimized, base::Unretained(widget)),
        minimized, base::Seconds(5));
    EXPECT_TRUE(waiter.Wait());
  }

  // Make an NSWindow with a close button and a title bar to use as a parent.
  // This NSWindow is backed by a widget that is not exposed to the caller.
  // To destroy the Widget, the native NSWindow must be closed.
  NativeWidgetMacTestWindow* MakeClosableTitledNativeParent() {
    NativeWidgetMacTestWindow* native_parent = nil;
    Widget::InitParams parent_init_params =
        CreateParams(Widget::InitParams::TYPE_WINDOW);
    parent_init_params.bounds = gfx::Rect(100, 100, 200, 200);
    CreateWidgetWithTestWindow(std::move(parent_init_params), &native_parent);
    return native_parent;
  }

  // Same as the above, but creates a borderless NSWindow.
  NativeWidgetMacTestWindow* MakeBorderlessNativeParent() {
    NativeWidgetMacTestWindow* native_parent = nil;
    Widget::InitParams parent_init_params =
        CreateParams(Widget::InitParams::TYPE_WINDOW);
    parent_init_params.remove_standard_frame = true;
    parent_init_params.bounds = gfx::Rect(100, 100, 200, 200);
    CreateWidgetWithTestWindow(std::move(parent_init_params), &native_parent);
    return native_parent;
  }

  // Create a Widget backed by the NativeWidgetMacTestWindow NSWindow subclass.
  Widget* CreateWidgetWithTestWindow(Widget::InitParams params,
                                     NativeWidgetMacTestWindow** window) {
    Widget* widget = new Widget;
    params.native_widget = new TestWindowNativeWidgetMac(widget);
    widget->Init(std::move(params));
    widget->Show();
    *window = base::apple::ObjCCastStrict<NativeWidgetMacTestWindow>(
        widget->GetNativeWindow().GetNativeNSWindow());
    EXPECT_TRUE(*window);
    return widget;
  }

  // Create a child `Widget` of `parent` backed by the
  // `NativeWidgetMacTestWindow` `NSWindow` subclass, without showing it.
  Widget* CreateChildWidgetWithTestWindow(Widget* parent,
                                          NativeWidgetMacTestWindow** window) {
    Widget* child = new Widget;
    Widget::InitParams params = CreateParams(Widget::InitParams::TYPE_WINDOW);
    params.bounds = gfx::Rect(100, 100, 200, 200);
    params.parent = parent->GetNativeView();
    params.native_widget = new TestWindowNativeWidgetMac(child);
    child->Init(std::move(params));
    *window = base::apple::ObjCCastStrict<NativeWidgetMacTestWindow>(
        child->GetNativeWindow().GetNativeNSWindow());
    EXPECT_TRUE(*window);
    return child;
  }

  FocusManager* GetFocusManager(NativeWidgetMac* native_widget) const {
    return native_widget->focus_manager_;
  }
};

// TODO(crbug.com/567908586): Remove this test with the guard in
// ApplyNSWindowSizeConstraints().
TEST_F(NativeWidgetMacTest, SizeConstraintsAvoidRedundantStyleMaskChanges) {
  NativeWidgetMacTestWindow* window;
  Widget* widget = CreateWidgetWithTestWindow(
      CreateParams(Widget::InitParams::TYPE_WINDOW), &window);
  auto* bridge = BridgedNativeWidgetTestApi(widget).bridge();

  bridge->SetSizeConstraints(gfx::Size(100, 100), gfx::Size(500, 500), true,
                             true);
  const NSWindowStyleMask resizable_style_mask = window.styleMask;
  EXPECT_TRUE(resizable_style_mask & NSWindowStyleMaskResizable);
  const int style_mask_count = window.setStyleMaskCount;

  bridge->SetSizeConstraints(gfx::Size(120, 130), gfx::Size(600, 700), true,
                             true);
  EXPECT_EQ(style_mask_count, window.setStyleMaskCount);
  EXPECT_EQ(resizable_style_mask, window.styleMask);
  EXPECT_TRUE(NSEqualSizes(NSMakeSize(120, 130), window.contentMinSize));
  EXPECT_TRUE(NSEqualSizes(NSMakeSize(600, 700), window.contentMaxSize));

  bridge->SetSizeConstraints(gfx::Size(120, 130), gfx::Size(600, 700), false,
                             true);
  EXPECT_GT(window.setStyleMaskCount, style_mask_count);
  EXPECT_EQ(resizable_style_mask & ~NSWindowStyleMaskResizable,
            window.styleMask);

  widget->CloseNow();
}

TEST_F(NativeWidgetMacTest, ScreenshotProtectionTracksWindowSize) {
  struct CaptureExclusionCall {
    NSRect frame;
    bool allow;
  };

  NativeWidgetMacTestWindow* window;
  Widget::InitParams params =
      CreateParams(Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.bounds = gfx::Rect(100, 100, 200, 150);
  Widget* widget = CreateWidgetWithTestWindow(std::move(params), &window);

  std::vector<CaptureExclusionCall> calls;
  BridgedNativeWidgetTestApi(widget).SetCaptureExclusionApplier(
      base::BindRepeating(
          [](std::vector<CaptureExclusionCall>* calls, NSWindow* window,
             bool allow) { calls->push_back({window.frame, allow}); },
          &calls));

  const NSRect initial_frame = window.frame;
  widget->SetAllowScreenshots(false);
  ASSERT_EQ(1u, calls.size());
  EXPECT_FALSE(calls.back().allow);
  EXPECT_TRUE(NSEqualRects(initial_frame, calls.back().frame));

  const NSRect expanded_frame = NSMakeRect(
      initial_frame.origin.x, initial_frame.origin.y,
      initial_frame.size.width + 100, initial_frame.size.height + 100);
  [window setFrame:expanded_frame display:NO];
  const NSRect resized_frame = window.frame;
  EXPECT_GT(resized_frame.size.width, initial_frame.size.width);
  EXPECT_GT(resized_frame.size.height, initial_frame.size.height);
  ASSERT_EQ(2u, calls.size());
  EXPECT_FALSE(calls.back().allow);
  EXPECT_TRUE(NSEqualRects(resized_frame, calls.back().frame));

  widget->SetAllowScreenshots(true);
  ASSERT_EQ(3u, calls.size());
  EXPECT_TRUE(calls.back().allow);

  [window setFrame:initial_frame display:NO];
  EXPECT_EQ(3u, calls.size());

  widget->CloseNow();
}

TEST_F(NativeWidgetMacTest, ExcludeOwnedWindowsFromCapture) {
  struct CaptureExclusionCall {
    NSRect frame;
    bool allow;
  };

  NativeWidgetMacTestWindow* parent_window = nil;
  Widget::InitParams parent_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  parent_params.bounds = gfx::Rect(100, 100, 400, 300);
  Widget* parent_widget =
      CreateWidgetWithTestWindow(std::move(parent_params), &parent_window);

  std::vector<CaptureExclusionCall> parent_calls;
  BridgedNativeWidgetTestApi(parent_widget).SetCaptureExclusionApplier(
      base::BindRepeating(
          [](std::vector<CaptureExclusionCall>* calls, NSWindow* window,
             bool allow) { calls->push_back({window.frame, allow}); },
          &parent_calls));

  // Exclude parent from capture.
  parent_widget->SetAllowScreenshots(false);
  EXPECT_FALSE(parent_widget->AreScreenshotsAllowed());
  ASSERT_EQ(1u, parent_calls.size());
  EXPECT_FALSE(parent_calls.back().allow);

  // Create a child widget and install a capture exclusion test applier.
  NativeWidgetMacTestWindow* child_window = nil;
  Widget::InitParams child_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  child_params.bounds = gfx::Rect(150, 150, 200, 150);
  Widget* child_widget =
      CreateWidgetWithTestWindow(std::move(child_params), &child_window);

  std::vector<CaptureExclusionCall> child_calls;
  BridgedNativeWidgetTestApi(child_widget).SetCaptureExclusionApplier(
      base::BindRepeating(
          [](std::vector<CaptureExclusionCall>* calls, NSWindow* window,
             bool allow) { calls->push_back({window.frame, allow}); },
          &child_calls));

  NativeWidgetMacNSWindowHost* child_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          child_widget->GetNativeWindow());
  NativeWidgetMacNSWindowHost* parent_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          parent_widget->GetNativeWindow());
  ASSERT_TRUE(child_host);
  ASSERT_TRUE(parent_host);

  // When attached to the excluded parent, the child window should inherit
  // screenshot exclusion at the bridge level.
  child_host->SetParent(parent_host);
  EXPECT_EQ(parent_host, child_host->parent());
  ASSERT_EQ(1u, child_calls.size());
  EXPECT_FALSE(child_calls.back().allow);
  EXPECT_TRUE(NSEqualRects(child_window.frame, child_calls.back().frame));

  // Resizing the child while exclusion is active updates the exclusion shape to
  // the new frame.
  const NSRect child_initial_frame = child_window.frame;
  const NSRect child_expanded_frame =
      NSMakeRect(child_initial_frame.origin.x, child_initial_frame.origin.y,
                 child_initial_frame.size.width + 50,
                 child_initial_frame.size.height + 50);
  [child_window setFrame:child_expanded_frame display:NO];
  ASSERT_EQ(2u, child_calls.size());
  EXPECT_FALSE(child_calls.back().allow);
  EXPECT_TRUE(NSEqualRects(child_window.frame, child_calls.back().frame));

  // Setting parent to true propagates to child.
  parent_widget->SetAllowScreenshots(true);
  EXPECT_TRUE(parent_widget->AreScreenshotsAllowed());
  ASSERT_EQ(2u, parent_calls.size());
  EXPECT_TRUE(parent_calls.back().allow);
  ASSERT_EQ(3u, child_calls.size());
  EXPECT_TRUE(child_calls.back().allow);

  // Reparenting when both parent and child allow screenshots does not trigger
  // capture exclusion updates.
  child_host->SetParent(nullptr);
  child_host->SetParent(parent_host);
  EXPECT_EQ(3u, child_calls.size());

  // Setting parent to false sets child to false as well.
  parent_widget->SetAllowScreenshots(false);
  EXPECT_FALSE(parent_widget->AreScreenshotsAllowed());
  ASSERT_EQ(3u, parent_calls.size());
  EXPECT_FALSE(parent_calls.back().allow);
  ASSERT_EQ(4u, child_calls.size());
  EXPECT_FALSE(child_calls.back().allow);

  // A child that is false still is false once removed from a true parent.
  child_widget->SetAllowScreenshots(false);
  EXPECT_FALSE(child_widget->AreScreenshotsAllowed());
  ASSERT_EQ(5u, child_calls.size());
  EXPECT_FALSE(child_calls.back().allow);

  parent_widget->SetAllowScreenshots(true);
  ASSERT_EQ(4u, parent_calls.size());
  EXPECT_TRUE(parent_calls.back().allow);
  ASSERT_EQ(6u, child_calls.size());
  EXPECT_FALSE(child_calls.back().allow);

  child_host->SetParent(nullptr);
  ASSERT_EQ(7u, child_calls.size());
  EXPECT_FALSE(child_calls.back().allow);

  child_widget->CloseNow();
  parent_widget->CloseNow();
}

class WidgetChangeObserver : public TestWidgetObserver {
 public:
  explicit WidgetChangeObserver(Widget* widget) : TestWidgetObserver(widget) {}

  WidgetChangeObserver(const WidgetChangeObserver&) = delete;
  WidgetChangeObserver& operator=(const WidgetChangeObserver&) = delete;

  void WaitForVisibleCounts(int gained, int lost) {
    if (gained_visible_count_ >= gained && lost_visible_count_ >= lost) {
      return;
    }

    target_gained_visible_count_ = gained;
    target_lost_visible_count_ = lost;

    base::RunLoop run_loop;
    run_loop_ = &run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), TestTimeouts::action_timeout());
    run_loop.Run();
    run_loop_ = nullptr;
  }

  int gained_visible_count() const { return gained_visible_count_; }
  int lost_visible_count() const { return lost_visible_count_; }

 private:
  // WidgetObserver:
  void OnWidgetVisibilityChanged(Widget* widget, bool visible) override {
    ++(visible ? gained_visible_count_ : lost_visible_count_);
    if (run_loop_ && gained_visible_count_ >= target_gained_visible_count_ &&
        lost_visible_count_ >= target_lost_visible_count_) {
      run_loop_->Quit();
    }
  }

  int gained_visible_count_ = 0;
  int lost_visible_count_ = 0;
  int target_gained_visible_count_ = 0;
  int target_lost_visible_count_ = 0;
  raw_ptr<base::RunLoop> run_loop_ = nullptr;
};

class WorkspaceChangeTestWidget : public Widget {
 public:
  WorkspaceChangeTestWidget() = default;

  WorkspaceChangeTestWidget(const WorkspaceChangeTestWidget&) = delete;
  WorkspaceChangeTestWidget& operator=(const WorkspaceChangeTestWidget&) =
      delete;

  // Widget:
  void OnNativeWidgetWorkspaceChanged() override {
    Widget::OnNativeWidgetWorkspaceChanged();
    workspace_changed_count_++;
  }

  int workspace_changed_count() const { return workspace_changed_count_; }

 private:
  int workspace_changed_count_ = 0;
};

// This class gives public access to the protected ctor of
// BubbleDialogDelegateView.
class SimpleBubbleView : public BubbleDialogDelegateView {
  METADATA_HEADER(SimpleBubbleView, BubbleDialogDelegateView)

 public:
  SimpleBubbleView() = default;

  SimpleBubbleView(const SimpleBubbleView&) = delete;
  SimpleBubbleView& operator=(const SimpleBubbleView&) = delete;

  ~SimpleBubbleView() override = default;
};

BEGIN_METADATA(SimpleBubbleView)
END_METADATA

class CustomTooltipView : public View, public ViewObserver {
  METADATA_HEADER(CustomTooltipView, View)

 public:
  CustomTooltipView(const std::u16string& tooltip, View* tooltip_handler) {
    SetTooltipText(tooltip);
    if (tooltip_handler) {
      tooltip_handler_observation_.Observe(tooltip_handler);
    }
  }

  CustomTooltipView(const CustomTooltipView&) = delete;
  CustomTooltipView& operator=(const CustomTooltipView&) = delete;

  View* GetTooltipHandlerForPoint(const gfx::Point& point) override {
    return tooltip_handler_observation_.IsObserving()
               ? tooltip_handler_observation_.GetSource()
               : this;
  }

  // ViewObserver::
  void OnViewIsDeleting(View* observed_view) override {
    tooltip_handler_observation_.Reset();
  }

 private:
  base::ScopedObservation<View, ViewObserver> tooltip_handler_observation_{
      this};
};

BEGIN_METADATA(CustomTooltipView)
END_METADATA

// A Widget subclass that exposes counts to calls made to OnMouseEvent().
class MouseTrackingWidget : public Widget {
 public:
  int GetMouseEventCount(ui::EventType type) { return counts_[type]; }
  void OnMouseEvent(ui::MouseEvent* event) override {
    ++counts_[event->type()];
    Widget::OnMouseEvent(event);
  }

 private:
  std::map<ui::EventType, int> counts_;
};

// Test visibility states triggered externally.
// TODO(crbug.com/40270349): Flaky.
TEST_F(NativeWidgetMacTest, DISABLED_HideAndShowExternally) {
  Widget* widget = CreateTopLevelPlatformWidget();
  NSWindow* ns_window = widget->GetNativeWindow().GetNativeNSWindow();
  WidgetChangeObserver observer(widget);

  // Should initially be hidden.
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_FALSE([ns_window isVisible]);
  EXPECT_EQ(0, observer.gained_visible_count());
  EXPECT_EQ(0, observer.lost_visible_count());

  widget->Show();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_TRUE([ns_window isVisible]);
  EXPECT_EQ(1, observer.gained_visible_count());
  EXPECT_EQ(0, observer.lost_visible_count());

  widget->Hide();
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_FALSE([ns_window isVisible]);
  EXPECT_EQ(1, observer.gained_visible_count());
  EXPECT_EQ(1, observer.lost_visible_count());

  widget->Show();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_TRUE([ns_window isVisible]);
  EXPECT_EQ(2, observer.gained_visible_count());
  EXPECT_EQ(1, observer.lost_visible_count());

  // Test when hiding individual windows.
  [ns_window orderOut:nil];
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_FALSE([ns_window isVisible]);
  EXPECT_EQ(2, observer.gained_visible_count());
  EXPECT_EQ(2, observer.lost_visible_count());

  [ns_window orderFront:nil];
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_TRUE([ns_window isVisible]);
  EXPECT_EQ(3, observer.gained_visible_count());
  EXPECT_EQ(2, observer.lost_visible_count());

  // Test when hiding the entire application. This doesn't send an orderOut:
  // to the NSWindow.
  [NSApp hide:nil];
  // When the activation policy is NSApplicationActivationPolicyRegular, the
  // calls via NSApp are asynchronous, and the run loop needs to be flushed.
  // With NSApplicationActivationPolicyProhibited, the following
  // WaitForVisibleCounts calls are superfluous, but don't hurt.
  observer.WaitForVisibleCounts(3, 3);
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_FALSE([ns_window isVisible]);
  EXPECT_EQ(3, observer.gained_visible_count());
  EXPECT_EQ(3, observer.lost_visible_count());

  [NSApp unhideWithoutActivation];
  observer.WaitForVisibleCounts(4, 3);
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_TRUE([ns_window isVisible]);
  EXPECT_EQ(4, observer.gained_visible_count());
  EXPECT_EQ(3, observer.lost_visible_count());

  // Hide again to test unhiding with an activation.
  [NSApp hide:nil];
  observer.WaitForVisibleCounts(4, 4);
  EXPECT_EQ(4, observer.lost_visible_count());
  [NSApp unhide:nil];
  observer.WaitForVisibleCounts(5, 4);
  EXPECT_EQ(5, observer.gained_visible_count());

  // Hide again to test makeKeyAndOrderFront:.
  [ns_window orderOut:nil];
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_FALSE([ns_window isVisible]);
  EXPECT_EQ(5, observer.gained_visible_count());
  EXPECT_EQ(5, observer.lost_visible_count());

  [ns_window makeKeyAndOrderFront:nil];
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_TRUE([ns_window isVisible]);
  EXPECT_EQ(6, observer.gained_visible_count());
  EXPECT_EQ(5, observer.lost_visible_count());

  // No change when closing.
  widget->CloseNow();
  EXPECT_EQ(5, observer.lost_visible_count());
  EXPECT_EQ(6, observer.gained_visible_count());
}

// Check methods that should not be implemented by NativeWidgetMac.
TEST_F(NativeWidgetMacTest, NotImplemented) {
  NSWindow* native_parent = MakeBorderlessNativeParent();
  NativeWidgetMacNSWindowHost* window_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          gfx::NativeWindow(native_parent));

  EXPECT_FALSE(window_host->native_widget_mac()->WillExecuteCommand(
      5001, ui::mojom::WindowOpenDisposition::kCurrentTab, true));
  EXPECT_FALSE(window_host->native_widget_mac()->ExecuteCommand(
      5001, ui::mojom::WindowOpenDisposition::kCurrentTab, true));

  [native_parent close];
}

// Tests the WindowFrameTitlebarHeight method.
TEST_F(NativeWidgetMacTest, WindowFrameTitlebarHeight) {
  NSWindow* native_parent = MakeBorderlessNativeParent();
  NativeWidgetMacNSWindowHost* window_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          gfx::NativeWindow(native_parent));

  bool override_titlebar_height = true;
  float titlebar_height = 100.0;
  window_host->native_widget_mac()->GetWindowFrameTitlebarHeight(
      &override_titlebar_height, &titlebar_height);

  EXPECT_EQ(false, override_titlebar_height);
  EXPECT_EQ(0.0, titlebar_height);

  [native_parent close];
}

// Tests for IsVisibleOnAllWorkspaces notification.
TEST_F(NativeWidgetMacTest, VisibleOnAllWorkspacesNotify) {
  auto* widget = new WorkspaceChangeTestWidget;
  Widget::InitParams params = CreateParams(Widget::InitParams::TYPE_WINDOW);
  params.native_widget =
      CreatePlatformNativeWidgetImpl(widget, kStubCapture, nullptr);
  widget->Init(std::move(params));
  widget->Show();

  EXPECT_EQ(0, widget->workspace_changed_count());

  // Set true.
  widget->SetVisibleOnAllWorkspaces(true);
  EXPECT_EQ(1, widget->workspace_changed_count());

  // Set false.
  widget->SetVisibleOnAllWorkspaces(false);
  EXPECT_EQ(2, widget->workspace_changed_count());

  // Simulating an external change.
  NSWindow* ns_window = widget->GetNativeWindow().GetNativeNSWindow();
  [ns_window setCollectionBehavior:[ns_window collectionBehavior] |
                                   NSWindowCollectionBehaviorCanJoinAllSpaces];
  BridgedNativeWidgetTestApi(widget).CheckAndNotifyAllWorkspacesStateChanged();
  EXPECT_EQ(3, widget->workspace_changed_count());

  widget->CloseNow();
}

// A view that counts calls to OnPaint().
class PaintCountView : public View {
  METADATA_HEADER(PaintCountView, View)

 public:
  PaintCountView() { SetBounds(0, 0, 100, 100); }

  PaintCountView(const PaintCountView&) = delete;
  PaintCountView& operator=(const PaintCountView&) = delete;

  // View:
  void OnPaint(gfx::Canvas* canvas) override {
    EXPECT_TRUE(GetWidget()->IsVisible());
    ++paint_count_;
    if (run_loop_ && paint_count_ == target_paint_count_) {
      run_loop_->Quit();
    }
  }

  void WaitForPaintCount(int target) {
    if (paint_count_ == target) {
      return;
    }

    target_paint_count_ = target;
    base::RunLoop run_loop;
    run_loop_ = &run_loop;
    run_loop.Run();
    run_loop_ = nullptr;
  }

  int paint_count() { return paint_count_; }

 private:
  int paint_count_ = 0;
  int target_paint_count_ = 0;
  raw_ptr<base::RunLoop> run_loop_ = nullptr;
};

BEGIN_METADATA(PaintCountView)
END_METADATA

namespace {

// Records the visibility changes a widget reports to its observers.
class VisibilityRecordingWidgetObserver : public WidgetObserver {
 public:
  explicit VisibilityRecordingWidgetObserver(Widget* widget) {
    observation_.Observe(widget);
  }

  const std::vector<bool>& visibility_changes() const {
    return visibility_changes_;
  }
  const std::vector<bool>& on_screen_changes() const {
    return on_screen_changes_;
  }

  // WidgetObserver:
  void OnWidgetVisibilityChanged(Widget* widget, bool visible) override {
    visibility_changes_.push_back(visible);
  }
  void OnWidgetVisibilityOnScreenChanged(Widget* widget,
                                         bool visible) override {
    on_screen_changes_.push_back(visible);
  }
  void OnWidgetDestroying(Widget* widget) override { observation_.Reset(); }

 private:
  std::vector<bool> visibility_changes_;
  std::vector<bool> on_screen_changes_;
  base::ScopedObservation<Widget, WidgetObserver> observation_{this};
};

}  // namespace

// Test that a child widget is only added to its parent NSWindow when the
// parent is on the active space. Otherwise, it may cause a space transition
// or order an unattached transient child window onto the currently active
// space. The child only becomes visible, and tells its observers, once it is
// added. See https://crbug.com/866760, http://b/565454675 and
// http://b/584370453.
TEST_F(NativeWidgetMacTest, ChildWidgetOnInactiveSpace) {
  NativeWidgetMacTestWindow* parent_window;
  NativeWidgetMacTestWindow* child_window;

  Widget::InitParams init_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  init_params.bounds = gfx::Rect(100, 100, 200, 200);
  Widget* parent =
      CreateWidgetWithTestWindow(std::move(init_params), &parent_window);

  parent_window.fakeOnInactiveSpace = YES;

  init_params.parent = parent->GetNativeView();
  Widget* child =
      CreateWidgetWithTestWindow(std::move(init_params), &child_window);
  VisibilityRecordingWidgetObserver visibility_observer(child);

  EXPECT_EQ(nil, child_window.parentWindow);
  EXPECT_FALSE([child_window isVisible]);
  EXPECT_FALSE(child->IsVisible());

  child->Activate();
  EXPECT_EQ(nil, child_window.parentWindow);
  EXPECT_FALSE([child_window isVisible]);
  EXPECT_FALSE(child->IsVisible());
  EXPECT_TRUE(visibility_observer.visibility_changes().empty());
  EXPECT_TRUE(visibility_observer.on_screen_changes().empty());

  parent_window.fakeOnInactiveSpace = NO;
  [NSWorkspace.sharedWorkspace.notificationCenter
      postNotificationName:NSWorkspaceActiveSpaceDidChangeNotification
                    object:NSWorkspace.sharedWorkspace];
  EXPECT_EQ(parent_window, child_window.parentWindow);
  EXPECT_TRUE([child_window isVisible]);
  EXPECT_TRUE(child->IsVisible());
  EXPECT_THAT(visibility_observer.visibility_changes(),
              testing::ElementsAre(true));
  // OmniboxPopupFullPresenter relies on this to focus a deferred popup.
  EXPECT_THAT(visibility_observer.on_screen_changes(),
              testing::ElementsAre(true));

  parent->CloseNow();
}

// Test that stacking a child widget whose attachment to its parent is
// deferred doesn't order it, unattached, onto the active space. The
// sublevel manager stacks child widgets right after they are shown.
TEST_F(NativeWidgetMacTest, StackDeferredChildOnInactiveSpace) {
  NativeWidgetMacTestWindow* parent_window;
  Widget::InitParams parent_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  parent_params.bounds = gfx::Rect(100, 100, 200, 200);
  Widget* parent =
      CreateWidgetWithTestWindow(std::move(parent_params), &parent_window);

  parent_window.fakeOnInactiveSpace = YES;

  NativeWidgetMacTestWindow* child_window;
  Widget* child = CreateChildWidgetWithTestWindow(parent, &child_window);
  ASSERT_TRUE(child_window);

  child->ShowInactive();
  EXPECT_EQ(nil, child_window.parentWindow);
  EXPECT_FALSE([child_window isVisible]);
  EXPECT_FALSE(child->IsVisible());

  child->StackAtTop();
  EXPECT_EQ(nil, child_window.parentWindow);
  EXPECT_FALSE([child_window isVisible]);
  EXPECT_FALSE(child->IsVisible());

  child->StackAboveWidget(parent);
  EXPECT_EQ(nil, child_window.parentWindow);
  EXPECT_FALSE([child_window isVisible]);
  EXPECT_FALSE(child->IsVisible());

  parent_window.fakeOnInactiveSpace = NO;
  [NSWorkspace.sharedWorkspace.notificationCenter
      postNotificationName:NSWorkspaceActiveSpaceDidChangeNotification
                    object:NSWorkspace.sharedWorkspace];
  EXPECT_EQ(parent_window, child_window.parentWindow);
  EXPECT_TRUE([child_window isVisible]);
  EXPECT_TRUE(child->IsVisible());

  parent->CloseNow();
}

// Test that stacking a child widget attached to a parent on the active space
// still orders it above its siblings, and keeps it attached and visible.
TEST_F(NativeWidgetMacTest, StackAttachedChildOnActiveSpace) {
  NativeWidgetMacTestWindow* parent_window;
  Widget::InitParams parent_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  parent_params.bounds = gfx::Rect(100, 100, 200, 200);
  Widget* parent =
      CreateWidgetWithTestWindow(std::move(parent_params), &parent_window);

  NativeWidgetMacTestWindow* child_window;
  Widget* child = CreateChildWidgetWithTestWindow(parent, &child_window);
  ASSERT_TRUE(child_window);
  NativeWidgetMacTestWindow* sibling_window;
  Widget* sibling = CreateChildWidgetWithTestWindow(parent, &sibling_window);
  ASSERT_TRUE(sibling_window);

  child->ShowInactive();
  sibling->ShowInactive();
  EXPECT_EQ(parent_window, child_window.parentWindow);
  EXPECT_TRUE([child_window isVisible]);
  EXPECT_TRUE(child->IsVisible());
  // A lower `orderedIndex` is further to the front.
  ASSERT_LT([sibling_window orderedIndex], [child_window orderedIndex]);

  child->StackAtTop();
  EXPECT_EQ(parent_window, child_window.parentWindow);
  EXPECT_TRUE([child_window isVisible]);
  EXPECT_TRUE(child->IsVisible());
  EXPECT_LT([child_window orderedIndex], [sibling_window orderedIndex]);

  parent->CloseNow();
}

// Test minimized states triggered externally, implied visibility and restored
// bounds whilst minimized.
TEST_F(NativeWidgetMacTest, MiniaturizeExternally) {
  WidgetAutoclosePtr widget(new Widget);
  Widget::InitParams init_params(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                                 Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(init_params));

  auto* view = widget->GetContentsView()->AddChildView(
      std::make_unique<PaintCountView>());
  NSWindow* ns_window = widget->GetNativeWindow().GetNativeNSWindow();
  WidgetChangeObserver observer(widget.get());

  widget->SetBounds(gfx::Rect(100, 100, 300, 300));

  EXPECT_TRUE(view->IsDrawn());
  EXPECT_EQ(0, view->paint_count());

  {
    views::test::PropertyWaiter visibility_waiter(
        base::BindRepeating(&Widget::IsVisible, base::Unretained(widget.get())),
        true);
    widget->Show();
    EXPECT_TRUE(visibility_waiter.Wait());
  }

  EXPECT_EQ(1, observer.gained_visible_count());
  EXPECT_EQ(0, observer.lost_visible_count());
  const gfx::Rect restored_bounds = widget->GetRestoredBounds();
  EXPECT_FALSE(restored_bounds.IsEmpty());
  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(widget->IsVisible());

  // Showing should paint.
  view->WaitForPaintCount(1);

  // First try performMiniaturize:, which requires a minimize button. Note that
  // Cocoa just blocks the UI thread during the animation, so no need to do
  // anything fancy to wait for it finish.
  {
    views::test::PropertyWaiter minimize_waiter(
        base::BindRepeating(&Widget::IsMinimized,
                            base::Unretained(widget.get())),
        true, base::Seconds(5));
    [ns_window performMiniaturize:nil];
    EXPECT_TRUE(minimize_waiter.Wait());
  }

  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_FALSE(widget->IsVisible());  // Minimizing also makes things invisible.
  EXPECT_EQ(1, observer.gained_visible_count());
  EXPECT_EQ(1, observer.lost_visible_count());
  EXPECT_EQ(restored_bounds, widget->GetRestoredBounds());

  // No repaint when minimizing. But note that this is partly due to not calling
  // [NSView setNeedsDisplay:YES] on the content view. The superview, which is
  // an NSThemeFrame, would repaint |view| if we had, because the miniaturize
  // button is highlighted for performMiniaturize.
  EXPECT_EQ(1, view->paint_count());

  {
    views::test::PropertyWaiter deminimize_waiter(
        base::BindRepeating(&Widget::IsMinimized,
                            base::Unretained(widget.get())),
        false);
    [ns_window deminiaturize:nil];
    EXPECT_TRUE(deminimize_waiter.Wait());
  }

  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_EQ(2, observer.gained_visible_count());
  EXPECT_EQ(1, observer.lost_visible_count());
  EXPECT_EQ(restored_bounds, widget->GetRestoredBounds());

  view->WaitForPaintCount(2);  // A single paint when deminiaturizing.
  EXPECT_FALSE([ns_window isMiniaturized]);

  {
    views::test::PropertyWaiter minimize_waiter(
        base::BindRepeating(&Widget::IsMinimized,
                            base::Unretained(widget.get())),
        true);
    widget->Minimize();
    EXPECT_TRUE(minimize_waiter.Wait());
  }

  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_TRUE([ns_window isMiniaturized]);
  EXPECT_EQ(2, observer.gained_visible_count());
  EXPECT_EQ(2, observer.lost_visible_count());
  EXPECT_EQ(restored_bounds, widget->GetRestoredBounds());
  EXPECT_EQ(2, view->paint_count());  // No paint when miniaturizing.

  {
    views::test::PropertyWaiter deminimize_waiter(
        base::BindRepeating(&Widget::IsMinimized,
                            base::Unretained(widget.get())),
        false);
    widget->Restore();  // If miniaturized, should deminiaturize.
    EXPECT_TRUE(deminimize_waiter.Wait());
  }

  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_FALSE([ns_window isMiniaturized]);
  EXPECT_EQ(3, observer.gained_visible_count());
  EXPECT_EQ(2, observer.lost_visible_count());
  EXPECT_EQ(restored_bounds, widget->GetRestoredBounds());
  view->WaitForPaintCount(3);

  {
    views::test::PropertyWaiter deminimize_waiter(
        base::BindRepeating(&Widget::IsMinimized,
                            base::Unretained(widget.get())),
        false);
    widget->Restore();  // If not miniaturized, does nothing.
    EXPECT_TRUE(deminimize_waiter.Wait());
  }

  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_FALSE([ns_window isMiniaturized]);
  EXPECT_EQ(3, observer.gained_visible_count());
  EXPECT_EQ(2, observer.lost_visible_count());
  EXPECT_EQ(restored_bounds, widget->GetRestoredBounds());
  EXPECT_EQ(3, view->paint_count());
}

// Tests that NativeWidgetMac::Show(ui::mojom::WindowShowState::kMinimized)
// minimizes the widget (previously it ordered its window out).
TEST_F(NativeWidgetMacTest, MinimizeByNativeShow) {
  WidgetAutoclosePtr widget(new Widget);
  Widget::InitParams init_params(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                                 Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(init_params));

  auto* view = widget->GetContentsView()->AddChildView(
      std::make_unique<PaintCountView>());
  WidgetChangeObserver observer(widget.get());

  widget->SetBounds(gfx::Rect(100, 100, 300, 300));

  EXPECT_TRUE(view->IsDrawn());
  EXPECT_EQ(0, view->paint_count());

  {
    views::test::PropertyWaiter visibility_waiter(
        base::BindRepeating(&Widget::IsVisible, base::Unretained(widget.get())),
        true, base::Seconds(5));
    widget->Show();
    EXPECT_TRUE(visibility_waiter.Wait());
  }

  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(widget->IsVisible());

  {
    views::test::PropertyWaiter minimize_waiter(
        base::BindRepeating(&Widget::IsMinimized,
                            base::Unretained(widget.get())),
        true);

    NativeWidgetMac* native_widget =
        static_cast<views::NativeWidgetMac*>(widget->native_widget());
    gfx::Rect restore_bounds(100, 100, 300, 300);
    native_widget->Show(ui::mojom::WindowShowState::kMinimized, restore_bounds);

    EXPECT_TRUE(minimize_waiter.Wait());
  }

  EXPECT_TRUE(widget->IsMinimized());
}

class NativeWidgetMacCompositorVisibilityTest
    : public NativeWidgetMacTest,
      public ::testing::WithParamInterface<bool> {
 public:
  NativeWidgetMacCompositorVisibilityTest() {
    feature_list_.InitWithFeatureState(
        features::kNotifyCompositorOfWindowVisibilityOnMacOs,
        NotifyCompositorOfVisibility());
  }

  bool NotifyCompositorOfVisibility() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that minimizing a window updates compositor visibility according to
// whether kNotifyCompositorOfWindowVisibilityOnMacOs is enabled, and restoring
// it marks the compositor as visible again and resumes painting.
TEST_P(NativeWidgetMacCompositorVisibilityTest,
       CompositorVisibilityOnMiniaturize) {
  const bool notify_enabled = NotifyCompositorOfVisibility();

  auto widget = std::make_unique<Widget>();
  Widget::InitParams init_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(init_params));

  auto* view = widget->GetContentsView()->AddChildView(
      std::make_unique<PaintCountView>());
  NSWindow* ns_window = widget->GetNativeWindow().GetNativeNSWindow();

  widget->SetBounds(gfx::Rect(100, 100, 300, 300));
  {
    views::test::PropertyWaiter visibility_waiter(
        base::BindRepeating(&Widget::IsVisible, base::Unretained(widget.get())),
        true);
    widget->Show();
    EXPECT_TRUE(visibility_waiter.Wait());
  }

  ASSERT_NE(nullptr, widget->GetCompositor());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  view->WaitForPaintCount(1);

  // 1. Minimize externally via Cocoa AppKit (performMiniaturize:).
  [ns_window performMiniaturize:nil];
  WaitForMinimized(widget.get());
  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_EQ(widget->GetCompositor()->IsVisible(), !notify_enabled);

  // Deminiaturize and verify compositor resumes and paints successfully.
  [ns_window deminiaturize:nil];
  WaitForMinimized(widget.get(), /*minimized=*/false);
  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  view->WaitForPaintCount(2);

  // 2. Also test views::Widget::Minimize() and views::Widget::Restore().
  widget->Minimize();
  WaitForMinimized(widget.get());
  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_EQ(widget->GetCompositor()->IsVisible(), !notify_enabled);

  widget->Restore();
  WaitForMinimized(widget.get(), /*minimized=*/false);
  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  view->WaitForPaintCount(3);
}

// Tests that a video capture lock keeps the compositor visible and unsuspended
// while the window is minimized, both when acquired before and while minimized,
// and that the lock is reference counted.
TEST_P(NativeWidgetMacCompositorVisibilityTest, VideoCaptureLock) {
  const bool notify_enabled = NotifyCompositorOfVisibility();

  auto widget = std::make_unique<Widget>();
  Widget::InitParams init_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(init_params));

  NativeWidgetMacNSWindowHost* host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget->GetNativeWindow());
  ASSERT_NE(nullptr, host);

  widget->SetBounds(gfx::Rect(100, 100, 300, 300));
  {
    views::test::PropertyWaiter visibility_waiter(
        base::BindRepeating(&Widget::IsVisible, base::Unretained(widget.get())),
        true);
    widget->Show();
    EXPECT_TRUE(visibility_waiter.Wait());
  }

  ASSERT_NE(nullptr, widget->GetCompositor());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  EXPECT_FALSE(widget->GetCompositor()->IsLocked());

  // Acquire a lock while the window is still visible. Note that this test
  // deliberately performs a single minimize and never restores: a
  // restore-then-minimize sequence races with the AppKit deminiaturize
  // animation, which causes the subsequent miniaturize request to be dropped.
  base::ScopedClosureRunner lock1 = host->CreateVideoCaptureLock();
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  EXPECT_FALSE(widget->GetCompositor()->IsLocked());

  // Minimizing while the lock is held keeps the compositor visible and
  // unsuspended, even when the window visibility notification feature is
  // enabled.
  widget->Minimize();
  WaitForMinimized(widget.get());
  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  EXPECT_FALSE(widget->GetCompositor()->IsLocked());

  // Releasing the last lock while minimized suspends and hides the compositor.
  lock1.RunAndReset();
  EXPECT_EQ(widget->GetCompositor()->IsVisible(), !notify_enabled);
  EXPECT_TRUE(widget->GetCompositor()->IsLocked());

  // Acquiring a lock while already minimized unsuspends the compositor and
  // makes it visible.
  base::ScopedClosureRunner lock2 = host->CreateVideoCaptureLock();
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  EXPECT_FALSE(widget->GetCompositor()->IsLocked());

  // Locks are reference counted: a second lock, then releasing only one of
  // them, keeps the compositor visible and unsuspended.
  base::ScopedClosureRunner lock3 = host->CreateVideoCaptureLock();
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  EXPECT_FALSE(widget->GetCompositor()->IsLocked());
  lock2.RunAndReset();
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  EXPECT_FALSE(widget->GetCompositor()->IsLocked());

  // Releasing the final lock returns the compositor to its suspended state.
  lock3.RunAndReset();
  EXPECT_EQ(widget->GetCompositor()->IsVisible(), !notify_enabled);
  EXPECT_TRUE(widget->GetCompositor()->IsLocked());
}

// Tests that destroying the Widget while a video capture lock is still held
// does not crash, and that releasing the stale lock afterwards is a safe no-op.
TEST_P(NativeWidgetMacCompositorVisibilityTest, WidgetDestroyedWhileLockHeld) {
  auto widget = std::make_unique<Widget>();
  Widget::InitParams init_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(init_params));

  NativeWidgetMacNSWindowHost* host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget->GetNativeWindow());
  ASSERT_NE(nullptr, host);

  widget->SetBounds(gfx::Rect(100, 100, 300, 300));
  {
    views::test::PropertyWaiter visibility_waiter(
        base::BindRepeating(&Widget::IsVisible, base::Unretained(widget.get())),
        true);
    widget->Show();
    EXPECT_TRUE(visibility_waiter.Wait());
  }

  // Hold a lock across the destruction of the widget and its window host.
  base::ScopedClosureRunner lock = host->CreateVideoCaptureLock();
  EXPECT_TRUE(lock);

  widget->CloseNow();
  widget.reset();

  // The lock now refers to a destroyed NativeWidgetMacNSWindowHost. Running it
  // must be a safe no-op thanks to the weak pointer bound into the closure.
  lock.RunAndReset();
}

INSTANTIATE_TEST_SUITE_P(,
                         NativeWidgetMacCompositorVisibilityTest,
                         ::testing::Bool());

// Tests that closing a window while it is minimized with an invisible
// compositor cleans up cleanly without assertions or crashes.
TEST_F(NativeWidgetMacTest, CloseWhileMinimized) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kNotifyCompositorOfWindowVisibilityOnMacOs);

  auto widget = std::make_unique<Widget>();
  Widget::InitParams init_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(init_params));

  NSWindow* ns_window = widget->GetNativeWindow().GetNativeNSWindow();
  widget->SetBounds(gfx::Rect(100, 100, 300, 300));
  widget->Show();

  ASSERT_NE(nullptr, widget->GetCompositor());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());

  [ns_window performMiniaturize:nil];
  WaitForMinimized(widget.get());
  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_FALSE(widget->GetCompositor()->IsVisible());

  // Close the widget while minimized and invisible.
  widget->CloseNow();
}

// Tests that switching to an inactive space hides the compositor, and
// that the window becoming visible via occlusion notifications (e.g. during a
// swipe gesture before the active space finishes changing) wakes up the
// compositor early and resumes painting.
TEST_F(NativeWidgetMacTest, CompositorVisibilityOnSpaceChange) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kNotifyCompositorOfSpaceVisibilityOnMacOs,
       ::features::kDetectSpaceChangeViaOcclusion},
      /*disabled_features=*/{});

  NativeWidgetMacTestWindow* test_window;
  Widget::InitParams init_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  init_params.bounds = gfx::Rect(100, 100, 300, 300);
  Widget* widget =
      CreateWidgetWithTestWindow(std::move(init_params), &test_window);

  auto* view = widget->GetContentsView()->AddChildView(
      std::make_unique<PaintCountView>());
  view->WaitForPaintCount(1);
  ASSERT_NE(nullptr, widget->GetCompositor());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());

  // 1. Move to inactive space -> compositor becomes invisible.
  test_window.fakeOnInactiveSpace = YES;
  [NSWorkspace.sharedWorkspace.notificationCenter
      postNotificationName:NSWorkspaceActiveSpaceDidChangeNotification
                    object:NSWorkspace.sharedWorkspace];
  EXPECT_FALSE(widget->GetCompositor()->IsVisible());

  // 2. Window gestures into view during a swipe (occlusion state becomes
  // visible before the active space transition commits).
  test_window.fakeOcclusionStateVisible = YES;
  [NSNotificationCenter.defaultCenter
      postNotificationName:NSWindowDidChangeOcclusionStateNotification
                    object:test_window];
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  view->WaitForPaintCount(2);

  // 3. Reset fake occlusion state, then complete space transition.
  test_window.fakeOcclusionStateVisible = NO;
  [NSNotificationCenter.defaultCenter
      postNotificationName:NSWindowDidChangeOcclusionStateNotification
                    object:test_window];
  EXPECT_FALSE(widget->GetCompositor()->IsVisible());

  test_window.fakeOnInactiveSpace = NO;
  [NSWorkspace.sharedWorkspace.notificationCenter
      postNotificationName:NSWorkspaceActiveSpaceDidChangeNotification
                    object:NSWorkspace.sharedWorkspace];
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
  view->WaitForPaintCount(3);

  widget->CloseNow();
}

// Tests for compositor visibility driven by window occlusion
// (`features::kNotifyCompositorOfWindowOcclusionOnMacOs`). Occlusion is
// injected through the bridge, as WindowOcclusionCheckerMac would.
class NativeWidgetMacOcclusionTest : public NativeWidgetMacTest {
 public:
  NativeWidgetMacOcclusionTest()
      : NativeWidgetMacOcclusionTest(
            {features::kNotifyCompositorOfWindowOcclusionOnMacOs}) {}

  explicit NativeWidgetMacOcclusionTest(
      const std::vector<base::test::FeatureRef>& enabled_features) {
    // Unless specified otherwise, only the occlusion feature is enabled:
    // window and space visibility notifications are off by default, and
    // automatic window registration with `WindowOcclusionCheckerMac` is
    // disabled so tests can manually inject occlusion state.
    feature_list_.InitWithFeatures(
        enabled_features,
        {remote_cocoa::features::kTrackAllTopLevelWindowsForOcclusion});
  }

  void SetUp() override {
    NativeWidgetMacTest::SetUp();
    [WindowOcclusionCheckerMac resetSharedInstanceForTesting];
    Widget::InitParams init_params =
        CreateParams(Widget::InitParams::TYPE_WINDOW);
    init_params.bounds = gfx::Rect(100, 100, 300, 300);
    NativeWidgetMacTestWindow* window = nil;
    widget_ = CreateWidgetWithTestWindow(std::move(init_params), &window);
    window_ = window;
    view_ = widget_->GetContentsView()->AddChildView(
        std::make_unique<PaintCountView>());
    view_->WaitForPaintCount(1);
    ASSERT_NE(nullptr, widget_->GetCompositor());
    ASSERT_TRUE(widget_->GetCompositor()->IsVisible());
  }

  void TearDown() override {
    view_ = nullptr;
    if (widget_) {
      widget_.ExtractAsDangling()->CloseNow();
    }
    window_ = nil;
    NativeWidgetMacTest::TearDown();
  }

 protected:
  NativeWidgetMacNSWindowHost* host() {
    return NativeWidgetMacNSWindowHost::GetFromNativeWindow(
        widget_->GetNativeWindow());
  }

  void SetOccluded(bool occluded) {
    remote_cocoa::NativeWidgetNSWindowBridge::GetFromNSWindow(window_)
        ->OnWindowOcclusionChanged(occluded);
  }

  base::OneShotTimer& hide_timer() {
    return host()->occlusion_hide_timer_for_testing();
  }

  // Reports the window as occluded and skips the hide delay. Callers should
  // wrap this in ASSERT_NO_FATAL_FAILURE().
  void SetOccludedAndApply() {
    SetOccluded(true);
    ASSERT_TRUE(hide_timer().IsRunning());
    hide_timer().FireNow();
    ASSERT_FALSE(CompositorVisible());
  }

  // Runs `action`, then waits for the view to be painted again.
  void ExpectRepaintAfter(base::OnceClosure action) {
    const int paint_count = view_->paint_count();
    std::move(action).Run();
    view_->WaitForPaintCount(paint_count + 1);
  }

  bool CompositorVisible() { return widget_->GetCompositor()->IsVisible(); }

  raw_ptr<Widget> widget_ = nullptr;
  raw_ptr<PaintCountView> view_ = nullptr;
  NativeWidgetMacTestWindow* __strong window_ = nil;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that occlusion hides the compositor after the hide delay, and that
// becoming unoccluded makes it visible again immediately and repaints.
TEST_F(NativeWidgetMacOcclusionTest, CompositorVisibilityOnOcclusion) {
  SetOccluded(true);
  // Debounced: still visible until the timer fires.
  EXPECT_TRUE(hide_timer().IsRunning());
  EXPECT_TRUE(CompositorVisible());

  hide_timer().FireNow();
  EXPECT_FALSE(CompositorVisible());

  // Redundant updates (the checker reports the state on every pass) are
  // ignored.
  SetOccluded(true);
  EXPECT_FALSE(hide_timer().IsRunning());
  EXPECT_FALSE(CompositorVisible());

  ExpectRepaintAfter(base::BindLambdaForTesting([&] {
    SetOccluded(false);
    EXPECT_TRUE(CompositorVisible());
  }));
}

// Tests that a brief occlusion never hides the compositor.
TEST_F(NativeWidgetMacOcclusionTest, Debounce) {
  SetOccluded(true);
  EXPECT_TRUE(hide_timer().IsRunning());

  // Repeated occluded notifications don't restart or duplicate the timer.
  SetOccluded(true);
  EXPECT_TRUE(hide_timer().IsRunning());

  SetOccluded(false);
  EXPECT_FALSE(hide_timer().IsRunning());
  EXPECT_TRUE(CompositorVisible());
}

// Tests that occlusion only toggles compositor visibility: the root layer stays
// visible and the compositor is not suspended.
TEST_F(NativeWidgetMacOcclusionTest, RootLayerUnchanged) {
  ASSERT_NO_FATAL_FAILURE(SetOccludedAndApply());
  EXPECT_TRUE(host()->layer()->visible());
  EXPECT_FALSE(widget_->GetCompositor()->IsLocked());
  // Occlusion does not affect on-screen visibility.
  EXPECT_TRUE(host()->IsVisibleOnScreen());
}

// Tests that an active video capture keeps the compositor visible while
// occluded.
TEST_F(NativeWidgetMacOcclusionTest, VideoCaptureKeepsCompositorVisible) {
  base::ScopedClosureRunner lock = host()->CreateVideoCaptureLock();
  SetOccluded(true);
  hide_timer().FireNow();
  EXPECT_TRUE(CompositorVisible());

  lock.RunAndReset();
  EXPECT_FALSE(CompositorVisible());

  SetOccluded(false);
  EXPECT_TRUE(CompositorVisible());
}

// Tests that occlusion and inactive space must both clear before the
// compositor becomes visible again.
class NativeWidgetMacOcclusionWithSpaceTest
    : public NativeWidgetMacOcclusionTest {
 public:
  NativeWidgetMacOcclusionWithSpaceTest()
      : NativeWidgetMacOcclusionTest(
            {features::kNotifyCompositorOfWindowOcclusionOnMacOs,
             features::kNotifyCompositorOfSpaceVisibilityOnMacOs}) {}
};

TEST_F(NativeWidgetMacOcclusionWithSpaceTest, CombinedWithSpaceVisibility) {
  ASSERT_NO_FATAL_FAILURE(SetOccludedAndApply());

  window_.fakeOnInactiveSpace = YES;
  [NSWorkspace.sharedWorkspace.notificationCenter
      postNotificationName:NSWorkspaceActiveSpaceDidChangeNotification
                    object:NSWorkspace.sharedWorkspace];
  EXPECT_FALSE(CompositorVisible());

  SetOccluded(false);
  EXPECT_FALSE(CompositorVisible());

  ExpectRepaintAfter(base::BindLambdaForTesting([&] {
    window_.fakeOnInactiveSpace = NO;
    [NSWorkspace.sharedWorkspace.notificationCenter
        postNotificationName:NSWorkspaceActiveSpaceDidChangeNotification
                      object:NSWorkspace.sharedWorkspace];
    EXPECT_TRUE(CompositorVisible());
  }));
}

// Tests that showing the window clears a stale occlusion state, without
// waiting for an unoccluded notification, and that a later occluded report
// (the checker reports the state on every pass) hides it again.
TEST_F(NativeWidgetMacOcclusionTest, ResetOnShow) {
  ASSERT_NO_FATAL_FAILURE(SetOccludedAndApply());

  // Hiding keeps the applied occlusion state.
  widget_->Hide();
  EXPECT_FALSE(CompositorVisible());

  ExpectRepaintAfter(base::BindLambdaForTesting([&] {
    widget_->Show();
    EXPECT_TRUE(CompositorVisible());
    EXPECT_FALSE(hide_timer().IsRunning());
  }));

  // The window is still covered: the checker's next pass re-occludes it.
  ASSERT_NO_FATAL_FAILURE(SetOccludedAndApply());
}

// Tests that a hide that is pending when the window is hidden is cancelled, and
// that occluded reports are ignored while the window is hidden.
TEST_F(NativeWidgetMacOcclusionTest, PendingHideCancelledOnHide) {
  SetOccluded(true);
  EXPECT_TRUE(hide_timer().IsRunning());

  widget_->Hide();
  EXPECT_FALSE(hide_timer().IsRunning());

  SetOccluded(true);
  EXPECT_FALSE(hide_timer().IsRunning());

  widget_->Show();
  EXPECT_FALSE(hide_timer().IsRunning());
  EXPECT_TRUE(CompositorVisible());
}

// Tests that occluded reports for a minimized window (the checker reports
// minimized windows as occluded on every pass) are ignored.
TEST_F(NativeWidgetMacOcclusionTest, MinimizedIgnoresOcclusion) {
  [window_ performMiniaturize:nil];
  WaitForMinimized(widget_);

  SetOccluded(true);
  EXPECT_FALSE(hide_timer().IsRunning());

  [window_ deminiaturize:nil];
  WaitForMinimized(widget_, /*minimized=*/false);
  EXPECT_TRUE(CompositorVisible());
}

// Tests that restoring a minimized window clears a stale occlusion state.
TEST_F(NativeWidgetMacOcclusionTest, ResetOnDeminiaturize) {
  ASSERT_NO_FATAL_FAILURE(SetOccludedAndApply());

  [window_ performMiniaturize:nil];
  WaitForMinimized(widget_);
  [window_ deminiaturize:nil];
  WaitForMinimized(widget_, /*minimized=*/false);

  EXPECT_TRUE(CompositorVisible());
}

// Tests that destroying the widget while a hide is pending cancels the timer
// cleanly.
TEST_F(NativeWidgetMacOcclusionTest, DestroyWithPendingHide) {
  SetOccluded(true);
  ASSERT_TRUE(hide_timer().IsRunning());

  view_ = nullptr;
  widget_.ExtractAsDangling()->CloseNow();
}

// Tests that occlusion has no effect when the feature is disabled.
TEST_F(NativeWidgetMacTest, CompositorOcclusionFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kNotifyCompositorOfWindowOcclusionOnMacOs);

  NativeWidgetMacTestWindow* window;
  Widget::InitParams init_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  init_params.bounds = gfx::Rect(100, 100, 300, 300);
  WidgetAutoclosePtr widget(
      CreateWidgetWithTestWindow(std::move(init_params), &window));
  ASSERT_NE(nullptr, widget->GetCompositor());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());

  remote_cocoa::NativeWidgetNSWindowBridge::GetFromNSWindow(window)
      ->OnWindowOcclusionChanged(true);
  NativeWidgetMacNSWindowHost* host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget->GetNativeWindow());
  EXPECT_FALSE(host->occlusion_hide_timer_for_testing().IsRunning());
  EXPECT_TRUE(widget->GetCompositor()->IsVisible());
}

// End-to-end integration tests for the real `WindowOcclusionCheckerMac` ->
// `NativeWidgetNSWindowBridge` -> `NativeWidgetMacNSWindowHost` ->
// `ui::Compositor` pipeline on pure-Views windows.
class NativeWidgetMacOcclusionCheckerIntegrationTest
    : public NativeWidgetMacTest {
 public:
  NativeWidgetMacOcclusionCheckerIntegrationTest() {
    feature_list_.InitWithFeatures(
        {remote_cocoa::features::kTrackAllTopLevelWindowsForOcclusion,
         features::kNotifyCompositorOfWindowOcclusionOnMacOs},
        {});
  }

  void SetUp() override {
    NativeWidgetMacTest::SetUp();
    if (![WindowOcclusionCheckerMac
            manualOcclusionDetectionSupportedForCurrentMacOSVersion]) {
      GTEST_SKIP()
          << "Manual window occlusion detection is broken on macOS 13.0-13.2.";
    }
    [WindowOcclusionCheckerMac resetSharedInstanceForTesting];
  }

  void TearDown() override {
    NativeWidgetMacTest::TearDown();
    [WindowOcclusionCheckerMac resetSharedInstanceForTesting];
  }

 protected:
  // Creates a shown top-level test window with `fakeOcclusionStateVisible =
  // YES` and simulates an initial compositor frame swap so its `alphaValue` is
  // restored to `1.0` under `kAlphaInsteadOfCATransaction`.
  Widget* CreateOpaqueShownTestWidget(const gfx::Rect& bounds,
                                      NativeWidgetMacTestWindow** out_window) {
    Widget* widget = new Widget;
    Widget::InitParams init_params =
        CreateParams(Widget::InitParams::TYPE_WINDOW);
    init_params.bounds = bounds;
    init_params.native_widget = new TestWindowNativeWidgetMac(widget);
    widget->Init(std::move(init_params));

    NativeWidgetMacTestWindow* window =
        base::apple::ObjCCastStrict<NativeWidgetMacTestWindow>(
            widget->GetNativeWindow().GetNativeNSWindow());
    window.fakeOcclusionStateVisible = YES;

    widget->Show();
    BridgedNativeWidgetTestApi(widget).SimulateFrameSwap(
        widget->GetClientAreaBoundsInScreen().size());
    EXPECT_EQ(1.0, window.alphaValue);

    *out_window = window;
    return widget;
  }

  void FlushOcclusionUpdates() {
    ASSERT_TRUE(base::test::RunUntil([] {
      return ![[WindowOcclusionCheckerMac sharedInstance]
          occlusionStateUpdatesAreScheduledForTesting];
    }));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(NativeWidgetMacOcclusionCheckerIntegrationTest,
       SameSizeWindowOcclusionEndToEnd) {
  const gfx::Rect kBounds(100, 100, 300, 300);
  NativeWidgetMacTestWindow* window_a = nil;
  WidgetAutoclosePtr widget_a(CreateOpaqueShownTestWidget(kBounds, &window_a));
  auto* view_a = widget_a->GetContentsView()->AddChildView(
      std::make_unique<PaintCountView>());
  view_a->WaitForPaintCount(1);

  WindowOcclusionCheckerMac* checker =
      [WindowOcclusionCheckerMac sharedInstance];
  ASSERT_TRUE(checker);
  EXPECT_TRUE([checker isTrackingWindow:window_a]);

  FlushOcclusionUpdates();
  NativeWidgetMacNSWindowHost* host_a =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget_a->GetNativeWindow());
  EXPECT_FALSE([window_a isOccluded]);
  EXPECT_FALSE(host_a->occlusion_hide_timer_for_testing().IsRunning());
  EXPECT_TRUE(widget_a->GetCompositor()->IsVisible());

  // Stack an opaque pure-Views window of the exact same frame in front of
  // `window_a`.
  NativeWidgetMacTestWindow* window_b = nil;
  WidgetAutoclosePtr widget_b(CreateOpaqueShownTestWidget(kBounds, &window_b));
  EXPECT_TRUE([checker isTrackingWindow:window_b]);
  ASSERT_TRUE(NSEqualRects(window_a.frame, window_b.frame));

  FlushOcclusionUpdates();
  EXPECT_TRUE([window_a isOccluded]);
  EXPECT_FALSE([window_b isOccluded]);
  ASSERT_TRUE(host_a->occlusion_hide_timer_for_testing().IsRunning());
  EXPECT_TRUE(widget_a->GetCompositor()->IsVisible());

  host_a->occlusion_hide_timer_for_testing().FireNow();
  EXPECT_FALSE(widget_a->GetCompositor()->IsVisible());

  // Hiding the covering window un-occludes `window_a` on the next checker pass
  // and immediately restores compositor visibility + triggers a repaint.
  const int paint_count_before_unocclude = view_a->paint_count();
  widget_b->Hide();
  FlushOcclusionUpdates();
  EXPECT_FALSE([window_a isOccluded]);
  EXPECT_TRUE(widget_a->GetCompositor()->IsVisible());
  view_a->WaitForPaintCount(paint_count_before_unocclude + 1);
}

TEST_F(NativeWidgetMacOcclusionCheckerIntegrationTest,
       ChildAndTooltipWidgetsIgnored) {
  const gfx::Rect kBounds(100, 100, 300, 300);
  NativeWidgetMacTestWindow* parent_window = nil;
  WidgetAutoclosePtr parent_widget(
      CreateOpaqueShownTestWidget(kBounds, &parent_window));

  WindowOcclusionCheckerMac* checker =
      [WindowOcclusionCheckerMac sharedInstance];
  ASSERT_TRUE(checker);
  EXPECT_TRUE([checker isTrackingWindow:parent_window]);

  // A child bubble widget is not registered as a tracked top-level window.
  Widget::InitParams child_params =
      CreateParams(Widget::InitParams::TYPE_BUBBLE);
  child_params.parent = parent_widget->GetNativeView();
  child_params.bounds = kBounds;
  NativeWidgetMacTestWindow* child_window = nil;
  WidgetAutoclosePtr child_widget(
      CreateWidgetWithTestWindow(std::move(child_params), &child_window));
  EXPECT_FALSE([checker isTrackingWindow:child_window]);

  // Dynamically detaching the child widget makes it a tracked top-level window,
  // and re-attaching it to `parent_widget` unregisters it again.
  Widget::ReparentNativeView(child_widget->GetNativeView(), gfx::NativeView());
  EXPECT_TRUE([checker isTrackingWindow:child_window]);
  Widget::ReparentNativeView(child_widget->GetNativeView(),
                             parent_widget->GetNativeView());
  EXPECT_FALSE([checker isTrackingWindow:child_window]);

  // A tooltip widget is also excluded even without a parent.
  Widget::InitParams tooltip_params =
      CreateParams(Widget::InitParams::TYPE_TOOLTIP);
  tooltip_params.bounds = gfx::Rect(120, 120, 80, 30);
  NativeWidgetMacTestWindow* tooltip_window = nil;
  WidgetAutoclosePtr tooltip_widget(
      CreateWidgetWithTestWindow(std::move(tooltip_params), &tooltip_window));
  EXPECT_FALSE([checker isTrackingWindow:tooltip_window]);

  // Closing the child/tooltip widgets and then the top-level widget unregisters
  // `parent_window` cleanly (note: closing `parent_widget` first would destroy
  // `child_widget` before `WidgetAutoclosePtr` runs).
  child_widget.reset();
  tooltip_widget.reset();
  parent_widget.reset();
  EXPECT_FALSE([checker isTrackingWindow:parent_window]);
}

TEST_F(NativeWidgetMacTest,
       OcclusionCheckerInertWhenTrackAllTopLevelWindowsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::
                                kNotifyCompositorOfWindowOcclusionOnMacOs},
      /*disabled_features=*/{
          remote_cocoa::features::kTrackAllTopLevelWindowsForOcclusion});
  [WindowOcclusionCheckerMac resetSharedInstanceForTesting];
  WindowOcclusionCheckerMac* checker =
      [WindowOcclusionCheckerMac sharedInstance];
  ASSERT_TRUE(checker);

  const gfx::Rect kBounds(100, 100, 300, 300);
  Widget::InitParams params_a = CreateParams(Widget::InitParams::TYPE_WINDOW);
  params_a.bounds = kBounds;
  NativeWidgetMacTestWindow* window_a = nil;
  WidgetAutoclosePtr widget_a(
      CreateWidgetWithTestWindow(std::move(params_a), &window_a));
  window_a.fakeOcclusionStateVisible = YES;
  BridgedNativeWidgetTestApi(widget_a.get())
      .SimulateFrameSwap(widget_a->GetClientAreaBoundsInScreen().size());

  Widget::InitParams params_b = CreateParams(Widget::InitParams::TYPE_WINDOW);
  params_b.bounds = kBounds;
  NativeWidgetMacTestWindow* window_b = nil;
  WidgetAutoclosePtr widget_b(
      CreateWidgetWithTestWindow(std::move(params_b), &window_b));
  window_b.fakeOcclusionStateVisible = YES;
  BridgedNativeWidgetTestApi(widget_b.get())
      .SimulateFrameSwap(widget_b->GetClientAreaBoundsInScreen().size());

  EXPECT_FALSE([checker isTrackingWindow:window_a]);
  EXPECT_FALSE([checker isTrackingWindow:window_b]);

  ASSERT_TRUE(base::test::RunUntil([checker] {
    return ![checker occlusionStateUpdatesAreScheduledForTesting];
  }));
  NativeWidgetMacNSWindowHost* host_a =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget_a->GetNativeWindow());
  EXPECT_FALSE([window_a isOccluded]);
  EXPECT_FALSE(host_a->occlusion_hide_timer_for_testing().IsRunning());
  EXPECT_TRUE(widget_a->GetCompositor()->IsVisible());

  widget_b.reset();
  widget_a.reset();
  [WindowOcclusionCheckerMac resetSharedInstanceForTesting];
}

TEST_F(NativeWidgetMacTest, MiniaturizeFramelessWindow) {
  // Create a widget without a minimize button.
  Widget* widget = CreateTopLevelFramelessPlatformWidget();
  NSWindow* ns_window = widget->GetNativeWindow().GetNativeNSWindow();
  widget->SetBounds(gfx::Rect(100, 100, 300, 300));
  widget->Show();
  EXPECT_FALSE(widget->IsMinimized());

  // This should fail, since performMiniaturize: requires a minimize button.
  [ns_window performMiniaturize:nil];
  EXPECT_FALSE(widget->IsMinimized());

  // But this should work.
  {
    views::test::PropertyWaiter minimize_waiter(
        base::BindRepeating(&Widget::IsMinimized, base::Unretained(widget)),
        true, base::Seconds(5));
    widget->Minimize();
    EXPECT_TRUE(minimize_waiter.Wait());
  }

  EXPECT_TRUE(widget->IsMinimized());

  // Test closing while minimized.
  widget->CloseNow();
}

// Simple view for the SetCursor test that overrides View::GetCursor().
class CursorView : public View {
  METADATA_HEADER(CursorView, View)

 public:
  CursorView(int x, const ui::Cursor& cursor) : cursor_(cursor) {
    SetBounds(x, 0, 100, 300);
  }

  CursorView(const CursorView&) = delete;
  CursorView& operator=(const CursorView&) = delete;

  // View:
  ui::Cursor GetCursor(const ui::MouseEvent& event) override { return cursor_; }

 private:
  ui::Cursor cursor_;
};

BEGIN_METADATA(CursorView)
END_METADATA

// Test for Widget::SetCursor(). There is no Widget::GetCursor(), so this uses
// -[NSCursor currentCursor] to validate expectations. Note that currentCursor
// is just "the top cursor on the application's cursor stack.", which is why it
// is safe to use this in a non-interactive UI test with the EventGenerator.
TEST_F(NativeWidgetMacTest, SetCursor) {
  NSCursor* arrow = [NSCursor arrowCursor];
  NSCursor* hand = [NSCursor pointingHandCursor];
  NSCursor* ibeam = [NSCursor IBeamCursor];

  Widget* widget = CreateTopLevelPlatformWidget();
  widget->SetBounds(gfx::Rect(0, 0, 300, 300));
  auto* view_hand = widget->non_client_view()->frame_view()->AddChildView(
      std::make_unique<CursorView>(0, ui::mojom::CursorType::kHand));
  auto* view_ibeam = widget->non_client_view()->frame_view()->AddChildView(
      std::make_unique<CursorView>(100, ui::mojom::CursorType::kIBeam));
  widget->Show();
  NSWindow* widget_window = widget->GetNativeWindow().GetNativeNSWindow();

  // Events used to simulate tracking rectangle updates. These are not passed to
  // toolkit-views, so it only matters whether they are inside or outside the
  // content area.
  const gfx::Rect bounds = widget->GetWindowBoundsInScreen();
  NSEvent* event_in_content = cocoa_test_event_utils::MouseEventAtPoint(
      NSMakePoint(bounds.x(), bounds.y()), NSEventTypeMouseMoved, 0);
  NSEvent* event_out_of_content = cocoa_test_event_utils::MouseEventAtPoint(
      NSMakePoint(-50, -50), NSEventTypeMouseMoved, 0);

  EXPECT_NE(arrow, hand);
  EXPECT_NE(arrow, ibeam);

  // Make arrow the current cursor.
  [arrow set];
  EXPECT_EQ(arrow, [NSCursor currentCursor]);

  // Use an event generator to ask views code to set the cursor. However, note
  // that this does not cause Cocoa to generate tracking rectangle updates.
  ui::test::EventGenerator event_generator(GetContext(),
                                           gfx::NativeWindow(widget_window));

  // Move the mouse over the first view, then simulate a tracking rectangle
  // update. Verify that the cursor changed from arrow to hand type.
  event_generator.MoveMouseTo(view_hand->GetBoundsInScreen().CenterPoint());
  [widget_window cursorUpdate:event_in_content];
  EXPECT_EQ(hand, [NSCursor currentCursor]);

  // A tracking rectangle update not in the content area should forward to
  // the native NSWindow implementation, which sets the arrow cursor.
  [widget_window cursorUpdate:event_out_of_content];
  EXPECT_EQ(arrow, [NSCursor currentCursor]);

  // Now move to the second view.
  event_generator.MoveMouseTo(view_ibeam->GetBoundsInScreen().CenterPoint());
  [widget_window cursorUpdate:event_in_content];
  EXPECT_EQ(ibeam, [NSCursor currentCursor]);

  // Moving to the third view (but remaining in the content area) should also
  // forward to the native NSWindow implementation.
  event_generator.MoveMouseTo(widget->non_client_view()
                                  ->frame_view()
                                  ->GetBoundsInScreen()
                                  .bottom_right());
  [widget_window cursorUpdate:event_in_content];
  EXPECT_EQ(arrow, [NSCursor currentCursor]);

  widget->CloseNow();
}

// Tests that a widget which isn't key applies its cursor while a child window
// that opted in through -ancestorsUpdateCursorWhileKey is key.
TEST_F(NativeWidgetMacTest, SetCursorWhileChildWindowIsKey) {
  NSCursor* arrow = [NSCursor arrowCursor];
  NSCursor* hand = [NSCursor pointingHandCursor];
  NSCursor* ibeam = [NSCursor IBeamCursor];

  NativeWidgetMacTestWindow* parent_window = nil;
  Widget* parent = CreateWidgetWithTestWindow(
      CreateParams(Widget::InitParams::TYPE_WINDOW), &parent_window);
  parent->SetBounds(gfx::Rect(0, 0, 300, 300));
  auto* view_hand = parent->non_client_view()->frame_view()->AddChildView(
      std::make_unique<CursorView>(0, ui::mojom::CursorType::kHand));
  auto* view_ibeam = parent->non_client_view()->frame_view()->AddChildView(
      std::make_unique<CursorView>(100, ui::mojom::CursorType::kIBeam));

  Widget::InitParams child_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  child_params.parent = parent->GetNativeView();
  child_params.bounds = gfx::Rect(20, 20, 100, 100);
  NativeWidgetMacTestWindow* child_window = nil;
  Widget* child =
      CreateWidgetWithTestWindow(std::move(child_params), &child_window);

  [child_window makeKeyWindow];
  ASSERT_TRUE([child_window isKeyWindow]);
  ASSERT_FALSE([parent_window isKeyWindow]);

  ui::test::EventGenerator event_generator(GetContext(),
                                           gfx::NativeWindow(parent_window));

  // A key child that didn't opt in: the parent's cursor is not applied.
  [arrow set];
  event_generator.MoveMouseTo(view_hand->GetBoundsInScreen().CenterPoint());
  EXPECT_EQ(arrow, [NSCursor currentCursor]);

  // Once the child opts in, the parent's cursor changes are applied.
  child_window.fakeAncestorsUpdateCursorWhileKey = YES;
  event_generator.MoveMouseTo(view_ibeam->GetBoundsInScreen().CenterPoint());
  EXPECT_EQ(ibeam, [NSCursor currentCursor]);
  event_generator.MoveMouseTo(view_hand->GetBoundsInScreen().CenterPoint());
  EXPECT_EQ(hand, [NSCursor currentCursor]);

  // They are not applied while the feature is disabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        remote_cocoa::features::kMacCursorUpdatesUnderKeyChildWindow);
    [arrow set];
    event_generator.MoveMouseTo(view_ibeam->GetBoundsInScreen().CenterPoint());
    EXPECT_EQ(arrow, [NSCursor currentCursor]);
  }

  child->CloseNow();
  parent->CloseNow();
}

// AppKit resets the cursor when the key window changes. Tests that a widget
// holding mouse capture applies its cursor again when a child window that opted
// in through -ancestorsUpdateCursorWhileKey becomes key.
TEST_F(NativeWidgetMacTest, ReappliesCursorWhenChildWindowBecomesKeyInCapture) {
  NSCursor* arrow = [NSCursor arrowCursor];
  NSCursor* hand = [NSCursor pointingHandCursor];

  NativeWidgetMacTestWindow* parent_window = nil;
  Widget* parent = CreateWidgetWithTestWindow(
      CreateParams(Widget::InitParams::TYPE_WINDOW), &parent_window);
  parent->SetBounds(gfx::Rect(0, 0, 300, 300));
  auto* view_hand = parent->non_client_view()->frame_view()->AddChildView(
      std::make_unique<CursorView>(0, ui::mojom::CursorType::kHand));

  Widget::InitParams child_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  child_params.parent = parent->GetNativeView();
  child_params.bounds = gfx::Rect(20, 20, 100, 100);
  NativeWidgetMacTestWindow* child_window = nil;
  Widget* child =
      CreateWidgetWithTestWindow(std::move(child_params), &child_window);

  BridgedNativeWidgetTestApi(parent).bridge()->SetCursor(hand);
  [child_window makeKeyWindow];
  ASSERT_TRUE([child_window isKeyWindow]);
  child_window.fakeAncestorsUpdateCursorWhileKey = YES;

  // Without capture, the parent leaves the cursor alone.
  [arrow set];
  [child_window becomeKeyWindow];
  EXPECT_EQ(arrow, [NSCursor currentCursor]);

  parent->SetCapture(view_hand);

  // A key child that didn't opt in doesn't trigger it.
  child_window.fakeAncestorsUpdateCursorWhileKey = NO;
  [arrow set];
  [child_window becomeKeyWindow];
  EXPECT_EQ(arrow, [NSCursor currentCursor]);
  child_window.fakeAncestorsUpdateCursorWhileKey = YES;

  // Neither does anything while the feature is disabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        remote_cocoa::features::kMacCursorUpdatesUnderKeyChildWindow);
    [arrow set];
    [child_window becomeKeyWindow];
    EXPECT_EQ(arrow, [NSCursor currentCursor]);
  }

  // With capture, opt-in, and the feature enabled, the cursor is applied again.
  [arrow set];
  [child_window becomeKeyWindow];
  EXPECT_EQ(hand, [NSCursor currentCursor]);

  parent->ReleaseCapture();
  child->CloseNow();
  parent->CloseNow();
}

// Attaching a child window resets its level. The window of a widget gets its
// level back, since that level was set on purpose. Other windows don't: AppKit
// attaches the highlight of a looked-up word and then the definition popover,
// and the highlight, which is created at a high level, has to end up behind
// the popover.
TEST_F(NativeWidgetMacTest, AddChildWindowRestoresLevelOfWidgetWindowsOnly) {
  Widget* parent = CreateTopLevelPlatformWidget();
  parent->Show();
  NSWindow* parent_window = parent->GetNativeWindow().GetNativeNSWindow();

  // Stands in for AppKit's _NSTextFinderOverlayWindow.
  NSWindow* appkit_window =
      [[NSWindow alloc] initWithContentRect:NSMakeRect(20, 20, 100, 100)
                                  styleMask:NSWindowStyleMaskBorderless
                                    backing:NSBackingStoreBuffered
                                      defer:NO];
  appkit_window.releasedWhenClosed = NO;
  appkit_window.level = NSPopUpMenuWindowLevel;
  [parent_window addChildWindow:appkit_window ordered:NSWindowAbove];
  EXPECT_EQ(parent_window.level, appkit_window.level);

  NativeWidgetMacNSWindow* widget_window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];
  widget_window.releasedWhenClosed = NO;
  widget_window.level = NSPopUpMenuWindowLevel;
  [parent_window addChildWindow:widget_window ordered:NSWindowAbove];
  EXPECT_EQ(NSPopUpMenuWindowLevel, widget_window.level);

  [parent_window removeChildWindow:appkit_window];
  [parent_window removeChildWindow:widget_window];
  [appkit_window close];
  [widget_window close];
  parent->CloseNow();
}

// Tests that the cursor is applied again in capture when a window that isn't a
// NativeWidgetMacNSWindow sits between the widget and the window that becomes
// key. In immersive fullscreen, AppKit's NSToolbarFullScreenWindow sits between
// the browser window and the overlay window that parents the omnibox popup.
TEST_F(NativeWidgetMacTest, ReappliesCursorInCaptureThroughNonWidgetWindow) {
  NSCursor* arrow = [NSCursor arrowCursor];
  NSCursor* hand = [NSCursor pointingHandCursor];

  NativeWidgetMacTestWindow* parent_window = nil;
  Widget* parent = CreateWidgetWithTestWindow(
      CreateParams(Widget::InitParams::TYPE_WINDOW), &parent_window);
  parent->SetBounds(gfx::Rect(0, 0, 300, 300));
  auto* view_hand = parent->non_client_view()->frame_view()->AddChildView(
      std::make_unique<CursorView>(0, ui::mojom::CursorType::kHand));

  Widget::InitParams child_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  child_params.parent = parent->GetNativeView();
  child_params.bounds = gfx::Rect(20, 20, 100, 100);
  NativeWidgetMacTestWindow* child_window = nil;
  Widget* child =
      CreateWidgetWithTestWindow(std::move(child_params), &child_window);

  // Stands in for AppKit's NSToolbarFullScreenWindow.
  NSWindow* toolbar_window =
      [[NSWindow alloc] initWithContentRect:NSMakeRect(20, 20, 100, 100)
                                  styleMask:NSWindowStyleMaskBorderless
                                    backing:NSBackingStoreBuffered
                                      defer:NO];
  toolbar_window.releasedWhenClosed = NO;
  [parent_window removeChildWindow:child_window];
  [parent_window addChildWindow:toolbar_window ordered:NSWindowAbove];
  [toolbar_window addChildWindow:child_window ordered:NSWindowAbove];
  ASSERT_EQ(toolbar_window, child_window.parentWindow);
  ASSERT_EQ(parent_window, toolbar_window.parentWindow);

  BridgedNativeWidgetTestApi(parent).bridge()->SetCursor(hand);
  [child_window makeKeyWindow];
  ASSERT_TRUE([child_window isKeyWindow]);
  child_window.fakeAncestorsUpdateCursorWhileKey = YES;

  // Without capture, the parent leaves the cursor alone.
  [arrow set];
  [child_window becomeKeyWindow];
  EXPECT_EQ(arrow, [NSCursor currentCursor]);

  // With capture, the cursor is applied again.
  parent->SetCapture(view_hand);
  [arrow set];
  [child_window becomeKeyWindow];
  EXPECT_EQ(hand, [NSCursor currentCursor]);

  parent->ReleaseCapture();
  child->CloseNow();
  [parent_window removeChildWindow:toolbar_window];
  [toolbar_window close];
  parent->CloseNow();
}

// Tests that an accessibility request from the system makes its way through to
// a views::Label filling the window.
TEST_F(NativeWidgetMacTest, AccessibilityIntegration) {
  Widget* widget = CreateTopLevelPlatformWidget();
  gfx::Rect screen_rect(50, 50, 100, 100);
  widget->SetBounds(screen_rect);

  const std::u16string test_string = u"Green";
  views::Label* label = new views::Label(test_string);
  label->SetBounds(0, 0, 100, 100);
  widget->GetContentsView()->AddChildViewRaw(label);
  widget->Show();

  // Accessibility hit tests come in Cocoa screen coordinates.
  NSRect nsrect = gfx::ScreenRectToNSRect(screen_rect);
  NSPoint midpoint = NSMakePoint(NSMidX(nsrect), NSMidY(nsrect));

  id hit = [widget->GetNativeWindow().GetNativeNSWindow()
      accessibilityHitTest:midpoint];
  ASSERT_TRUE([hit conformsToProtocol:@protocol(NSAccessibility)]);
  id<NSAccessibility> ax_hit = hit;
  id title = ax_hit.accessibilityValue;
  EXPECT_NSEQ(title, @"Green");

  widget->CloseNow();
}

namespace {

Widget* AttachPopupToNativeParent(NSWindow* native_parent) {
  NSView* anchor_view =
      [[NSView alloc] initWithFrame:native_parent.contentView.bounds];
  [native_parent.contentView addSubview:anchor_view];

  // Note: Don't use WidgetTest::CreateChildPlatformWidget because that makes
  // windows of TYPE_CONTROL which need a parent Widget to obtain the focus
  // manager.
  Widget* child = new Widget;
  Widget::InitParams init_params(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET);
  init_params.parent = gfx::NativeView(anchor_view);
  init_params.child = true;
  init_params.type = Widget::InitParams::TYPE_POPUP;
  child->Init(std::move(init_params));
  return child;
}

}  // namespace

// Tests creating a views::Widget parented off a native NSWindow.
TEST_F(NativeWidgetMacTest, NonWidgetParent) {
  NSWindow* native_parent = MakeBorderlessNativeParent();

  Widget::Widgets children =
      Widget::GetAllChildWidgets(gfx::NativeView(native_parent.contentView));
  EXPECT_EQ(1u, children.size());

  Widget* child = AttachPopupToNativeParent(native_parent);
  EXPECT_FALSE(child->is_top_level());
  TestWidgetObserver child_observer(child);

  // GetTopLevelNativeWidget() will go up through |native_parent|'s Widget.
  internal::NativeWidgetPrivate* top_level_widget =
      internal::NativeWidgetPrivate::GetTopLevelNativeWidget(
          child->GetNativeView());
  EXPECT_EQ(Widget::GetWidgetForNativeWindow(gfx::NativeWindow(native_parent)),
            top_level_widget->GetWidget());
  EXPECT_NE(child, top_level_widget->GetWidget());

  // To verify the parent, we need to use NativeWidgetMac APIs.
  NativeWidgetMacNSWindowHost* bridged_native_widget_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          child->GetNativeWindow());
  EXPECT_EQ(bridged_native_widget_host->parent()
                ->native_widget_mac()
                ->GetNativeWindow()
                .GetNativeNSWindow(),
            native_parent);

  const gfx::Rect child_bounds(50, 50, 200, 100);
  child->SetBounds(child_bounds);
  EXPECT_FALSE(child->IsVisible());
  EXPECT_EQ(0u, [[native_parent childWindows] count]);

  child->Show();
  EXPECT_TRUE(child->IsVisible());
  EXPECT_EQ(1u, [[native_parent childWindows] count]);
  EXPECT_EQ(child->GetNativeWindow().GetNativeNSWindow(),
            [native_parent childWindows][0]);
  EXPECT_EQ(native_parent,
            [child->GetNativeWindow().GetNativeNSWindow() parentWindow]);

  children.merge(
      Widget::GetAllChildWidgets(gfx::NativeView(native_parent.contentView)));
  ASSERT_EQ(2u, children.size());
  EXPECT_EQ(1u, children.count(child));

  // Only non-toplevel Widgets are positioned relative to the parent, so the
  // bounds set above should be in screen coordinates.
  EXPECT_EQ(child_bounds, child->GetWindowBoundsInScreen());

  // Removing the anchor view from its view hierarchy is permitted. This should
  // not break the relationship between the two windows.
  NSView* anchor_view = [[native_parent contentView] subviews][0];
  EXPECT_TRUE(anchor_view);
  [anchor_view removeFromSuperview];
  EXPECT_EQ(bridged_native_widget_host->parent()
                ->native_widget_mac()
                ->GetNativeWindow()
                .GetNativeNSWindow(),
            native_parent);

  // Closing the parent should close and destroy the child.
  EXPECT_FALSE(child_observer.widget_closed());
  [native_parent close];
  EXPECT_TRUE(child_observer.widget_closed());

  EXPECT_EQ(0u, [[native_parent childWindows] count]);
  [native_parent close];
}

// Tests that a key-status change does not crash when the child widget has no
// top-level widget, so Widget::GetFocusManager() returns null.
TEST_F(NativeWidgetMacTest, KeyStatusChangeWithNoTopLevelDoesNotCrash) {
  NSWindow* native_parent = MakeBorderlessNativeParent();
  Widget* child = AttachPopupToNativeParent(native_parent);
  child->Show();
  ASSERT_FALSE(child->is_top_level());

  NativeWidgetMacNSWindowHost* host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          child->GetNativeWindow());
  ASSERT_TRUE(host);

  // Without a parent host, GetTopLevelNativeWidget() resolves to the child,
  // which is not top-level and owns no FocusManager.
  host->SetParent(nullptr);
  ASSERT_EQ(nullptr, child->GetFocusManager());

  TestNativeViewFocusChangeListener focus_listener;
  base::ScopedObservation<NativeViewFocusManager, NativeViewFocusChangeListener>
      observation(&focus_listener);
  observation.Observe(NativeViewFocusManager::GetInstance());

  NativeWidgetMac* native_widget = host->native_widget_mac();

  // Pre-fix both branches dereference the null FocusManager and crash.
  native_widget->OnWindowKeyStatusChanged(
      /*is_key=*/true, /*is_content_first_responder=*/true);
  native_widget->OnWindowKeyStatusChanged(
      /*is_key=*/false, /*is_content_first_responder=*/true);

  // OnNativeFocus()/OnNativeBlur() still run; only the null deref is skipped.
  EXPECT_THAT(focus_listener.focus_changes(),
              testing::Contains(child->GetNativeView()));

  // The child is detached from `native_parent`, so close it directly.
  [child->GetNativeWindow().GetNativeNSWindow() close];
  [native_parent close];
}

// Tests that when a widget's window becomes key, its stored focused View is
// restored before activation observers are notified, like on Aura, so that a
// View that requested focus while the widget was inactive (see
// FocusManager::SetFocusedViewWithReason()) isn't overridden by observers that
// also restore focus on activation.
TEST_F(NativeWidgetMacTest, KeyStatusChangeRestoresFocusBeforeObservers) {
  WidgetAutoclosePtr widget(CreateTopLevelPlatformWidget());
  View* view =
      widget->GetContentsView()->AddChildView(std::make_unique<View>());
  view->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  FocusManager* focus_manager = widget->GetFocusManager();
  focus_manager->SetStoredFocusView(view);
  ASSERT_FALSE(focus_manager->GetFocusedView());

  // Records the focused View when the widget is activated.
  class FocusOnActivationObserver : public WidgetObserver {
   public:
    void OnWidgetActivationChanged(Widget* widget, bool active) override {
      if (active) {
        notified_ = true;
        focused_view_ = widget->GetFocusManager()->GetFocusedView();
      }
    }

    bool notified() const { return notified_; }
    View* focused_view() const { return focused_view_; }

   private:
    bool notified_ = false;
    raw_ptr<View> focused_view_ = nullptr;
  };
  FocusOnActivationObserver observer;
  base::ScopedObservation<Widget, WidgetObserver> observation(&observer);
  observation.Observe(widget.get());

  // Simulate the window becoming key.
  remote_cocoa::mojom::NativeWidgetNSWindowHost* host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget->GetNativeWindow());
  ASSERT_TRUE(host);
  host->OnWindowKeyStatusChanged(/*is_key=*/true,
                                 /*is_content_first_responder=*/true,
                                 /*full_keyboard_access_enabled=*/false);

  ASSERT_TRUE(observer.notified());
  EXPECT_EQ(view, observer.focused_view());
  EXPECT_EQ(view, focus_manager->GetFocusedView());

  host->OnWindowKeyStatusChanged(/*is_key=*/false,
                                 /*is_content_first_responder=*/true,
                                 /*full_keyboard_access_enabled=*/false);
}

// Tests that CloseAllWidgets behaves in various configurations.
TEST_F(NativeWidgetMacTest, CloseAllWidgetsValidState) {
  NativeWidgetMacTestWindow* __weak last_window_weak = nil;
  bool window_deallocated = false;
  @autoreleasepool {
    // First verify the behavior of CloseAllWidgets in the normal case, and how
    // [NSApp windows] changes in response to Widget closure.
    Widget* widget = CreateWidgetWithTestWindow(
        Widget::InitParams(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                           Widget::InitParams::TYPE_WINDOW),
        &last_window_weak);
    last_window_weak.deallocFlag = &window_deallocated;
    TestWidgetObserver observer(widget);
    EXPECT_TRUE([NSApp.windows containsObject:last_window_weak]);
    Widget::CloseAllWidgets();
    EXPECT_TRUE(observer.widget_closed());
  }

  // Since macOS 26 Tahoe the NSWindow may not be sychronously destroyed by
  // -[NSWindow close].
  EXPECT_TRUE(base::test::RunUntil([&]() { return window_deallocated; }));
  window_deallocated = false;

  NativeWidgetMacTestWindow* __strong last_window_strong = nil;
  @autoreleasepool {
    // Repeat, but now retain a reference and close the window before
    // CloseAllWidgets().
    Widget* widget = CreateWidgetWithTestWindow(
        Widget::InitParams(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                           Widget::InitParams::TYPE_WINDOW),
        &last_window_strong);
    last_window_strong.deallocFlag = &window_deallocated;
    TestWidgetObserver observer(widget);
    widget->CloseNow();
    EXPECT_TRUE(observer.widget_closed());
  }

  EXPECT_FALSE(window_deallocated);
  @autoreleasepool {
    Widget::CloseAllWidgets();
    last_window_strong = nil;
  }

  EXPECT_TRUE(base::test::RunUntil([&]() { return window_deallocated; }));

  // Repeat, with two Widgets. We can't control the order of window closure.
  // If the parent is closed first, it should tear down the child while
  // iterating over the windows. -[NSWindow close] will be sent to the child
  // twice, but that should be fine.
  Widget* parent = CreateTopLevelPlatformWidget();
  Widget* child = CreateChildPlatformWidget(parent->GetNativeView());
  parent->Show();
  child->Show();
  TestWidgetObserver parent_observer(parent);
  TestWidgetObserver child_observer(child);

  EXPECT_TRUE([[NSApp windows]
      containsObject:parent->GetNativeWindow().GetNativeNSWindow()]);
  EXPECT_TRUE([[NSApp windows]
      containsObject:child->GetNativeWindow().GetNativeNSWindow()]);
  Widget::CloseAllWidgets();
  EXPECT_TRUE(parent_observer.widget_closed());
  EXPECT_TRUE(child_observer.widget_closed());
}

// Tests closing the last remaining NSWindow reference via -windowWillClose:.
// This is a regression test for http://crbug.com/616701.
TEST_F(NativeWidgetMacTest, NonWidgetParentLastReference) {
  bool child_dealloced = false;
  bool native_parent_dealloced = false;
  NativeWidgetMacTestWindow* __weak native_parent = nil;
  @autoreleasepool {
    native_parent = MakeBorderlessNativeParent();
    native_parent.deallocFlag = &native_parent_dealloced;

    NativeWidgetMacTestWindow* window;
    Widget::InitParams init_params =
        CreateParams(Widget::InitParams::TYPE_POPUP);
    init_params.parent = gfx::NativeView(native_parent.contentView);
    init_params.bounds = gfx::Rect(0, 0, 100, 200);
    CreateWidgetWithTestWindow(std::move(init_params), &window);
    window.deallocFlag = &child_dealloced;
  }
  @autoreleasepool {
    // On 10.11, closing a weak reference on the parent window works, but older
    // versions of AppKit get upset if things are released inside -[NSWindow
    // close]. This test tries to establish a situation where the last reference
    // to the child window is released inside WidgetOwnerNSWindowAdapter::
    // OnWindowWillClose(). TODO(crbug.com/40208881): Is this still a
    // useful test? There is no such thing as "WidgetOwnerNSWindowAdapter" any
    // more.
    [native_parent close];
    native_parent = nil;
  }

  // It seems that exiting the autoreleasepool block does not immediately
  // trigger a release of its contents. Wait here for the deallocations to occur
  // before proceeding.
  EXPECT_TRUE(base::test::RunUntil([&]() { return child_dealloced; }));
  EXPECT_TRUE(base::test::RunUntil([&]() { return native_parent_dealloced; }));
}

// Tests visibility for a child of a native NSWindow, reshowing after a
// deminiaturize on the parent window (after attempting to show the child while
// the parent was miniaturized).
TEST_F(NativeWidgetMacTest, VisibleAfterNativeParentDeminiaturize) {
  NSWindow* native_parent = MakeBorderlessNativeParent();
  [native_parent makeKeyAndOrderFront:nil];

  WindowedNSNotificationObserver* miniaturizationObserver =
      [[WindowedNSNotificationObserver alloc]
          initForNotification:NSWindowDidMiniaturizeNotification
                       object:native_parent];
  [native_parent miniaturize:nil];
  [miniaturizationObserver wait];
  Widget* child = AttachPopupToNativeParent(native_parent);

  child->Show();
  EXPECT_FALSE([native_parent isVisible]);
  EXPECT_FALSE(child->IsVisible());  // Parent is hidden so child is also.

  WindowedNSNotificationObserver* deminiaturizationObserver =
      [[WindowedNSNotificationObserver alloc]
          initForNotification:NSWindowDidDeminiaturizeNotification
                       object:native_parent];
  [native_parent deminiaturize:nil];
  [deminiaturizationObserver wait];
  EXPECT_TRUE([native_parent isVisible]);
  // Don't WaitForVisibleCounts() here: deminiaturize is synchronous, so any
  // spurious _occlusion_ state change would have already occurred. Further
  // occlusion changes are not guaranteed to be triggered by the deminiaturize.
  EXPECT_TRUE(child->IsVisible());
  [native_parent close];
}

// Query the tooltip text that would be shown once the tooltip delay had
// elapsed.
std::u16string TooltipTextForWidget(Widget* widget) {
  // The actual location doesn't matter, since there is only one native view and
  // it fills the window. This just assumes the window is at least big enough
  // for a constant coordinate to be within it.
  NSPoint point = NSMakePoint(30, 30);
  NSView* view = [widget->GetNativeView().GetNativeNSView() hitTest:point];

  // Tool tips are vended by `NSViewToolTipOwner`s, which are registered with an
  // NSView by client code to provide a tooltip for a given point. Behind the
  // scenes, the NSView registers the `NSViewToolTipOwner`s with an
  // NSToolTipManager, which is completely private. This means that, in the
  // general case, an NSView cannot be queried for the tooltip that will be used
  // for any given situation.
  //
  // However, the ToolTipBaseView class is known to be its own
  // NSViewToolTipOwner, and that class is used as a base class for the relevant
  // views used. Therefore, if the class matches up, the tool tip can be
  // obtained that way. Do a hard cast, as this test utility function should
  // only be called on NSViews inheriting from that class.
  ToolTipBaseView* tool_tip_base_view =
      base::apple::ObjCCastStrict<ToolTipBaseView>(view);
  return base::SysNSStringToUTF16([tool_tip_base_view view:view
                                          stringForToolTip:0
                                                     point:point
                                                  userData:nullptr]);
}

// Tests tooltips. The test doesn't wait for tooltips to appear. That is, the
// test assumes Cocoa calls stringForToolTip: at appropriate times and that,
// when a tooltip is already visible, changing it causes an update. These were
// tested manually by inserting a base::RunLoop.Run().
TEST_F(NativeWidgetMacTest, Tooltips) {
  Widget* widget = CreateTopLevelPlatformWidget();
  gfx::Rect screen_rect(50, 50, 100, 100);
  widget->SetBounds(screen_rect);

  const std::u16string tooltip_back = u"Back";
  const std::u16string tooltip_front = u"Front";
  const std::u16string long_tooltip(2000, 'W');

  // Create a nested layout to test corner cases.
  LabelButton* back = widget->non_client_view()->frame_view()->AddChildView(
      std::make_unique<LabelButton>());
  back->SetBounds(10, 10, 80, 80);
  widget->Show();

  ui::test::EventGenerator event_generator(GetContext(),
                                           widget->GetNativeWindow());

  // Initially, there should be no tooltip.
  const gfx::Rect widget_bounds = widget->GetClientAreaBoundsInScreen();
  event_generator.MoveMouseTo(widget_bounds.CenterPoint());
  EXPECT_TRUE(TooltipTextForWidget(widget).empty());

  // Create a new button for the "front", and set the tooltip, but don't add it
  // to the view hierarchy yet.
  auto front_managed = std::make_unique<LabelButton>();
  front_managed->SetBounds(20, 20, 40, 40);
  front_managed->SetTooltipText(tooltip_front);

  // Changing the tooltip text shouldn't require an additional mousemove to take
  // effect.
  EXPECT_TRUE(TooltipTextForWidget(widget).empty());
  back->SetTooltipText(tooltip_back);
  EXPECT_EQ(tooltip_back, TooltipTextForWidget(widget));

  // Adding a new view under the mouse should also take immediate effect.
  LabelButton* front = back->AddChildView(std::move(front_managed));
  EXPECT_EQ(tooltip_front, TooltipTextForWidget(widget));

  // A long tooltip will be wrapped by Cocoa, but the full string should appear.
  // Note that render widget hosts clip at 1024 to prevent DOS, but in toolkit-
  // views the UI is more trusted.
  front->SetTooltipText(long_tooltip);
  EXPECT_EQ(long_tooltip, TooltipTextForWidget(widget));

  // Move the mouse to a different view - tooltip should change.
  event_generator.MoveMouseTo(back->GetBoundsInScreen().origin());
  EXPECT_EQ(tooltip_back, TooltipTextForWidget(widget));

  // Move the mouse off of any view, tooltip should clear.
  event_generator.MoveMouseTo(widget_bounds.origin());
  EXPECT_TRUE(TooltipTextForWidget(widget).empty());

  widget->CloseNow();
}

// Tests case when mouse events are handled in one Widget,
// but tooltip belongs to another.
// It happens in menus when a submenu is shown and the parent gets the
// MouseExit event.
TEST_F(NativeWidgetMacTest, TwoWidgetTooltips) {
  // Init two widgets, one above another.
  Widget* widget_below = CreateTopLevelPlatformWidget();
  widget_below->SetBounds(gfx::Rect(50, 50, 200, 200));

  Widget* widget_above =
      CreateChildPlatformWidget(widget_below->GetNativeView());
  widget_above->SetBounds(gfx::Rect(100, 0, 100, 200));

  const std::u16string tooltip_above = u"Front";
  CustomTooltipView* view_above = widget_above->GetContentsView()->AddChildView(
      std::make_unique<CustomTooltipView>(tooltip_above, nullptr));
  view_above->SetBoundsRect(widget_above->GetContentsView()->bounds());

  CustomTooltipView* view_below =
      widget_below->non_client_view()->frame_view()->AddChildView(
          std::make_unique<CustomTooltipView>(u"Back", view_above));
  view_below->SetBoundsRect(widget_below->GetContentsView()->bounds());

  widget_below->Show();
  widget_above->Show();

  // Move mouse above second widget and check that it returns tooltip
  // for second. Despite that event was handled in the first one.
  ui::test::EventGenerator event_generator(GetContext(),
                                           widget_below->GetNativeWindow());
  event_generator.MoveMouseTo(
      widget_above->GetWindowBoundsInScreen().CenterPoint());
  EXPECT_EQ(tooltip_above, TooltipTextForWidget(widget_below));

  widget_above->CloseNow();
  widget_below->CloseNow();
}

// Ensure captured mouse events correctly update dragging state in BaseView.
// Regression test for https://crbug.com/942452.
TEST_F(NativeWidgetMacTest, CapturedMouseUpClearsDrag) {
  MouseTrackingWidget* widget = new MouseTrackingWidget;
  Widget::InitParams init_params(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                                 Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(init_params));

  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  BridgedContentView* native_view = [window contentView];

  // Note: using native coordinates for consistency.
  [window setFrame:NSMakeRect(50, 50, 100, 100) display:YES animate:NO];
  NSEvent* enter_event = cocoa_test_event_utils::EnterEvent({50, 50}, window);
  NSEvent* exit_event = cocoa_test_event_utils::ExitEvent({200, 200}, window);

  widget->Show();
  EXPECT_EQ(0, widget->GetMouseEventCount(ui::EventType::kMouseEntered));
  EXPECT_EQ(0, widget->GetMouseEventCount(ui::EventType::kMouseExited));

  [native_view mouseEntered:enter_event];
  EXPECT_EQ(1, widget->GetMouseEventCount(ui::EventType::kMouseEntered));
  EXPECT_EQ(0, widget->GetMouseEventCount(ui::EventType::kMouseExited));

  [native_view mouseExited:exit_event];
  EXPECT_EQ(1, widget->GetMouseEventCount(ui::EventType::kMouseEntered));
  EXPECT_EQ(1, widget->GetMouseEventCount(ui::EventType::kMouseExited));

  // Send a click. Note a click may initiate a drag, so the mouse-up is sent as
  // a captured event.
  NSArray<NSEvent*>* click =
      cocoa_test_event_utils::MouseClickInView(native_view, 1);
  [native_view mouseDown:click[0]];
  [native_view processCapturedMouseEvent:click[1]];

  // After a click, Enter/Exit should still work.
  [native_view mouseEntered:enter_event];
  EXPECT_EQ(2, widget->GetMouseEventCount(ui::EventType::kMouseEntered));
  EXPECT_EQ(1, widget->GetMouseEventCount(ui::EventType::kMouseExited));

  [native_view mouseExited:exit_event];
  EXPECT_EQ(2, widget->GetMouseEventCount(ui::EventType::kMouseEntered));
  EXPECT_EQ(2, widget->GetMouseEventCount(ui::EventType::kMouseExited));

  widget->CloseNow();
}

namespace {

// While in scope, waits for a call to a swizzled objective C method, then quits
// a nested run loop.
class ScopedSwizzleWaiter {
 public:
  explicit ScopedSwizzleWaiter(Class target)
      : swizzler_(target,
                  [TestStopAnimationWaiter class],
                  @selector(setWindowStateForEnd)) {
    DCHECK(!instance_);
    instance_ = this;
  }

  ScopedSwizzleWaiter(const ScopedSwizzleWaiter&) = delete;
  ScopedSwizzleWaiter& operator=(const ScopedSwizzleWaiter&) = delete;

  ~ScopedSwizzleWaiter() { instance_ = nullptr; }

  static void OriginalSetWindowStateForEnd(id receiver, SEL method) {
    return instance_->CallMethodInternal(receiver, method);
  }

  void WaitForMethod() {
    if (method_called_) {
      return;
    }

    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), TestTimeouts::action_timeout());
    run_loop_ = &run_loop;
    run_loop.Run();
    run_loop_ = nullptr;
  }

  bool method_called() const { return method_called_; }

 private:
  void CallMethodInternal(id receiver, SEL selector) {
    DCHECK(!method_called_);
    method_called_ = true;
    if (run_loop_) {
      run_loop_->Quit();
    }
    swizzler_.InvokeOriginal<void>(receiver, selector);
  }

  static ScopedSwizzleWaiter* instance_;

  base::apple::ScopedObjCClassSwizzler swizzler_;
  raw_ptr<base::RunLoop> run_loop_ = nullptr;
  bool method_called_ = false;
};

ScopedSwizzleWaiter* ScopedSwizzleWaiter::instance_ = nullptr;

// Shows a modal widget and waits for the show animation to complete. Waiting is
// not compulsory (calling Close() while animating the show will cancel the show
// animation). However, testing with overlapping swizzlers is tricky.
Widget* ShowChildModalWidgetAndWait(NSWindow* native_parent) {
  Widget* modal_dialog_widget = views::DialogDelegate::CreateDialogWidget(
      NativeWidgetMacTest::MakeModalDialog(ui::mojom::ModalType::kChild),
      gfx::NativeWindow(), gfx::NativeView(native_parent.contentView));

  modal_dialog_widget->SetBounds(gfx::Rect(50, 50, 200, 150));
  EXPECT_FALSE(modal_dialog_widget->IsVisible());
  ScopedSwizzleWaiter show_waiter([ConstrainedWindowAnimationShow class]);

  EXPECT_FALSE(
      BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation());

  modal_dialog_widget->Show();
  // Visible immediately (although it animates from transparent).
  EXPECT_TRUE(modal_dialog_widget->IsVisible());
  NSAnimation* animation =
      BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation();
  EXPECT_TRUE(animation);
  EXPECT_TRUE([animation isAnimating]);

  // Run the animation.
  show_waiter.WaitForMethod();
  EXPECT_TRUE(modal_dialog_widget->IsVisible());
  EXPECT_TRUE(show_waiter.method_called());
  EXPECT_FALSE([animation isAnimating]);
  EXPECT_FALSE(
      BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation());
  return modal_dialog_widget;
}

// Shows a window-modal Widget (as a sheet).
Widget* ShowWindowModalWidget(NSWindow* native_parent) {
  Widget* sheet_widget = views::DialogDelegate::CreateDialogWidget(
      NativeWidgetMacTest::MakeModalDialog(ui::mojom::ModalType::kWindow),
      gfx::NativeWindow(), gfx::NativeView(native_parent.contentView));
  sheet_widget->Show();
  NSWindow* sheet_window = sheet_widget->GetNativeWindow().GetNativeNSWindow();
  EXPECT_TRUE(base::test::RunUntil([&]() { return [sheet_window isVisible]; }));
  return sheet_widget;
}

}  // namespace

// Runs with `kMacCloseTabModalsOnTimer` both enabled and disabled.
class NativeWidgetMacModalCloseTest
    : public NativeWidgetMacTest,
      public ::testing::WithParamInterface<bool> {
 public:
  NativeWidgetMacModalCloseTest() {
    feature_list_.InitWithFeatureState(
        remote_cocoa::features::kMacCloseTabModalsOnTimer, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests object lifetime for the show/hide animations used for child-modal
// windows.
TEST_P(NativeWidgetMacModalCloseTest, NativeWindowChildModalShowHide) {
  NSWindow* native_parent = MakeBorderlessNativeParent();
  {
    Widget* modal_dialog_widget = ShowChildModalWidgetAndWait(native_parent);
    TestWidgetObserver widget_observer(modal_dialog_widget);

    ScopedSwizzleWaiter hide_waiter([ConstrainedWindowAnimationHide class]);
    EXPECT_TRUE(modal_dialog_widget->IsVisible());
    EXPECT_FALSE(widget_observer.widget_closed());

    // Widget::Close() is always asynchronous, so we can check that the widget
    // is initially visible, but then it's destroyed.
    modal_dialog_widget->Close();
    EXPECT_TRUE(modal_dialog_widget->IsVisible());
    EXPECT_FALSE(hide_waiter.method_called());
    EXPECT_FALSE(widget_observer.widget_closed());

    // Wait for a hide to finish.
    hide_waiter.WaitForMethod();
    EXPECT_TRUE(hide_waiter.method_called());

    // The window should close along with the animation.
    EXPECT_TRUE(
        base::test::RunUntil([&] { return widget_observer.widget_closed(); }));
  }

  {
    // Make a new dialog to test another lifetime flow.
    Widget* modal_dialog_widget = ShowChildModalWidgetAndWait(native_parent);
    TestWidgetObserver widget_observer(modal_dialog_widget);

    // Start an asynchronous close as above.
    ScopedSwizzleWaiter hide_waiter([ConstrainedWindowAnimationHide class]);
    modal_dialog_widget->Close();
    EXPECT_FALSE(widget_observer.widget_closed());
    EXPECT_FALSE(hide_waiter.method_called());

    // Now close the _parent_ window to force a synchronous close of the child.
    [native_parent close];

    // Widget is destroyed immediately. No longer paints, but the animation is
    // still running.
    EXPECT_TRUE(widget_observer.widget_closed());
    EXPECT_FALSE(hide_waiter.method_called());

    // Wait for the hide again. It will call close on its retained copy of the
    // child NSWindow, but that's fine since all the C++ objects are detached.
    hide_waiter.WaitForMethod();
    EXPECT_TRUE(hide_waiter.method_called());
  }
}

INSTANTIATE_TEST_SUITE_P(, NativeWidgetMacModalCloseTest, ::testing::Bool());

// Tests that a child-modal window closes, and detaches from its parent, even if
// its hide animation never advances. That happens while the display is asleep.
TEST_F(NativeWidgetMacTest, NativeWindowChildModalClosesIfAnimationStalls) {
  NSWindow* native_parent = MakeBorderlessNativeParent();
  Widget* modal_dialog_widget = ShowChildModalWidgetAndWait(native_parent);
  NSWindow* modal_window =
      modal_dialog_widget->GetNativeWindow().GetNativeNSWindow();
  TestWidgetObserver widget_observer(modal_dialog_widget);
  EXPECT_TRUE([native_parent.childWindows containsObject:modal_window]);

  base::apple::ScopedObjCClassSwizzler stall_animation(
      [ConstrainedWindowAnimationHide class], [TestStalledAnimation class],
      @selector(startAnimation));
  modal_dialog_widget->Close();

  EXPECT_TRUE(
      base::test::RunUntil([&] { return widget_observer.widget_closed(); }));
  EXPECT_FALSE([native_parent.childWindows containsObject:modal_window]);

  [native_parent close];
}

// Verifies that the window wants mouse emulation for touchscreen touches where
// a child modal window blocks its content.
TEST_F(NativeWidgetMacTest,
       WantsMouseEmulationForDirectTouchBlockedByChildModal) {
  Widget* parent = CreateTopLevelPlatformWidget();
  parent->SetBounds(gfx::Rect(100, 100, 400, 300));
  // The left half of the window is content that a child modal window blocks,
  // such as a tab's web content while it shows a dialog.
  View* blocked_view = parent->GetContentsView()->AddChildView(
      std::make_unique<NativeViewHost>());
  blocked_view->SetBounds(0, 0, 200, 300);
  blocked_view->SetProperty(kIsBlockedByModalKey, true);
  parent->Show();

  NativeWidgetMacNSWindow* window =
      base::apple::ObjCCastStrict<NativeWidgetMacNSWindow>(
          parent->GetNativeWindow().GetNativeNSWindow());
  const NSPoint blocked_point =
      [window.contentView convertPoint:NSMakePoint(100, 150) toView:nil];
  const NSPoint other_point =
      [window.contentView convertPoint:NSMakePoint(300, 150) toView:nil];

  // Nothing is blocked until a child modal window is showing.
  EXPECT_FALSE([window wantsMouseEmulationForDirectTouchAtPoint:blocked_point]);

  Widget* modal = ShowChildModalWidgetAndWait(window);
  EXPECT_TRUE([window wantsMouseEmulationForDirectTouchAtPoint:blocked_point]);
  EXPECT_FALSE([window wantsMouseEmulationForDirectTouchAtPoint:other_point]);

  modal->CloseNow();
  parent->CloseNow();
}

// Tests that the first call into SetVisibilityState() restores the window state
// for windows that start off miniaturized in the dock.
TEST_F(NativeWidgetMacTest, ConfirmMinimizedWindowRestoration) {
  Widget* widget = new Widget;
  Widget::InitParams params = CreateParams(Widget::InitParams::TYPE_WINDOW);
  params.native_widget =
      CreatePlatformNativeWidgetImpl(widget, kStubCapture, nullptr);
  // Start the window off in the dock.
  params.show_state = ui::mojom::WindowShowState::kMinimized;
  params.workspace = kDummyWindowRestorationData;
  widget->Init(std::move(params));

  EXPECT_TRUE(BridgedNativeWidgetTestApi(widget).HasWindowRestorationData());

  // Show() ultimately invokes SetVisibilityState().
  widget->Show();

  EXPECT_FALSE(BridgedNativeWidgetTestApi(widget).HasWindowRestorationData());

  widget->CloseNow();
}

// Tests that the first call into SetVisibilityState() restores the window state
// for windows that start off visible.
TEST_F(NativeWidgetMacTest, ConfirmVisibleWindowRestoration) {
  Widget* widget = new Widget;
  Widget::InitParams params = CreateParams(Widget::InitParams::TYPE_WINDOW);
  params.native_widget =
      CreatePlatformNativeWidgetImpl(widget, kStubCapture, nullptr);
  params.show_state = ui::mojom::WindowShowState::kNormal;
  params.workspace = kDummyWindowRestorationData;
  widget->Init(std::move(params));

  EXPECT_TRUE(BridgedNativeWidgetTestApi(widget).HasWindowRestorationData());

  // Show() ultimately invokes SetVisibilityState().
  widget->Show();

  EXPECT_FALSE(BridgedNativeWidgetTestApi(widget).HasWindowRestorationData());

  widget->CloseNow();
}

// Tests that calls to Hide() a Widget cancel any in-progress show animation,
// and that clients can control the triggering of the animation.
TEST_F(NativeWidgetMacTest, ShowAnimationControl) {
  NSWindow* native_parent = MakeBorderlessNativeParent();
  Widget* modal_dialog_widget = views::DialogDelegate::CreateDialogWidget(
      MakeModalDialog(ui::mojom::ModalType::kChild), gfx::NativeWindow(),
      gfx::NativeView(native_parent.contentView));

  modal_dialog_widget->SetBounds(gfx::Rect(50, 50, 200, 150));
  EXPECT_FALSE(modal_dialog_widget->IsVisible());

  EXPECT_FALSE(
      BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation());
  modal_dialog_widget->Show();

  EXPECT_TRUE(modal_dialog_widget->IsVisible());
  NSAnimation* animation =
      BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation();
  EXPECT_TRUE(animation);
  EXPECT_TRUE([animation isAnimating]);

  // Hide without waiting for the animation to complete. Animation should cancel
  // and clear references from NativeWidgetNSWindowBridge.
  modal_dialog_widget->Hide();
  EXPECT_FALSE([animation isAnimating]);
  EXPECT_FALSE(
      BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation());
  animation = nil;

  // Disable animations and show again.
  modal_dialog_widget->SetVisibilityAnimationTransition(Widget::ANIMATE_NONE);
  modal_dialog_widget->Show();
  EXPECT_FALSE(BridgedNativeWidgetTestApi(modal_dialog_widget)
                   .show_animation());  // No animation this time.
  modal_dialog_widget->Hide();

  // Test after re-enabling.
  modal_dialog_widget->SetVisibilityAnimationTransition(Widget::ANIMATE_BOTH);
  modal_dialog_widget->Show();
  EXPECT_TRUE(BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation());
  animation = BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation();

  // Test whether disabling native animations also disables custom modal ones.
  modal_dialog_widget->SetVisibilityChangedAnimationsEnabled(false);
  modal_dialog_widget->Show();
  EXPECT_FALSE(BridgedNativeWidgetTestApi(modal_dialog_widget)
                   .show_animation());  // No animation this time.
  modal_dialog_widget->Hide();
  // Renable.
  modal_dialog_widget->SetVisibilityChangedAnimationsEnabled(true);
  modal_dialog_widget->Show();
  EXPECT_TRUE(BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation());
  animation = BridgedNativeWidgetTestApi(modal_dialog_widget).show_animation();

  // Closing should also cancel the animation.
  EXPECT_TRUE([animation isAnimating]);
  [native_parent close];
  EXPECT_FALSE([animation isAnimating]);
}

// Tests behavior of window-modal dialogs, displayed as sheets.
TEST_F(NativeWidgetMacTest, WindowModalSheet) {
  NSWindow* native_parent = MakeClosableTitledNativeParent();

  Widget* sheet_widget = views::DialogDelegate::CreateDialogWidget(
      MakeModalDialog(ui::mojom::ModalType::kWindow), gfx::NativeWindow(),
      gfx::NativeView(native_parent.contentView));

  WidgetChangeObserver widget_observer(sheet_widget);

  // Retain, to run checks after the Widget is torn down.
  NSWindow* sheet_window = sheet_widget->GetNativeWindow().GetNativeNSWindow();

  // Although there is no titlebar displayed, sheets need
  // NSWindowStyleMaskTitled in order to properly engage window-modal behavior
  // in AppKit.
  EXPECT_TRUE(NSWindowStyleMaskTitled & [sheet_window styleMask]);

  // But to properly size, sheets also need
  // NSWindowStyleMaskFullSizeContentView.
  EXPECT_TRUE(NSWindowStyleMaskFullSizeContentView & [sheet_window styleMask]);

  sheet_widget->SetBounds(gfx::Rect(50, 50, 200, 150));
  EXPECT_FALSE(sheet_widget->IsVisible());
  EXPECT_FALSE(sheet_widget->GetLayer()->IsVisible());

  NSButton* parent_close_button =
      [native_parent standardWindowButton:NSWindowCloseButton];
  EXPECT_TRUE(parent_close_button);
  EXPECT_TRUE([parent_close_button isEnabled]);

  base::RunLoop run_loop;
  base::RepeatingClosure quit_closure = run_loop.QuitClosure();
  bool did_observe = false;
  bool* did_observe_ptr = &did_observe;
  id observer = [[NSNotificationCenter defaultCenter]
      addObserverForName:NSWindowWillBeginSheetNotification
                  object:native_parent
                   queue:nil
              usingBlock:^(NSNotification* note) {
                // Ensure that before the sheet runs, the window contents would
                // be drawn.
                EXPECT_TRUE(sheet_widget->IsVisible());
                EXPECT_TRUE(sheet_widget->GetLayer()->IsVisible());
                *did_observe_ptr = true;
                quit_closure.Run();
              }];

  Widget::Widgets children =
      Widget::GetAllChildWidgets(gfx::NativeView(native_parent.contentView));
  ASSERT_EQ(2u, children.size());

  sheet_widget->Show();  // Should run the above block, then animate the sheet.
  run_loop.Run();
  EXPECT_TRUE(did_observe);
  [[NSNotificationCenter defaultCenter] removeObserver:observer];

  // Ensure sheets are included as a child.
  children.merge(
      Widget::GetAllChildWidgets(gfx::NativeView(native_parent.contentView)));
  ASSERT_EQ(2u, children.size());
  EXPECT_TRUE(children.count(sheet_widget));

  ASSERT_EQ(0U, native_parent.childWindows.count);

  // Modal, so the close button in the parent window should get disabled.
  EXPECT_FALSE([parent_close_button isEnabled]);

  // The sheet should be hidden and shown in step with the parent.
  widget_observer.WaitForVisibleCounts(1, 0);
  EXPECT_TRUE(sheet_widget->IsVisible());

  // TODO(tapted): Ideally [native_parent orderOut:nil] would also work here.
  // But it does not. AppKit's childWindow management breaks down after an
  // -orderOut: (see NativeWidgetNSWindowBridge::OnVisibilityChanged()). For
  // regular child windows, NativeWidgetNSWindowBridge fixes the behavior with
  // its own management. However, it can't do that for sheets without
  // encountering http://crbug.com/605098 and http://crbug.com/667602. -[NSApp
  // hide:] makes the NSWindow hidden in a different way, which does not break
  // like -orderOut: does. Which is good, because a user can always do -[NSApp
  // hide:], e.g., with Cmd+h, and that needs to work correctly.
  [NSApp hide:nil];

  widget_observer.WaitForVisibleCounts(1, 1);
  EXPECT_FALSE(sheet_widget->IsVisible());
  [native_parent makeKeyAndOrderFront:nil];
  ASSERT_EQ(0u, native_parent.childWindows.count);
  widget_observer.WaitForVisibleCounts(2, 1);
  EXPECT_TRUE(sheet_widget->IsVisible());

  // Trigger the close. Don't use CloseNow, since that tears down the UI before
  // the close sheet animation gets a chance to run (so it's banned).
  sheet_widget->Close();
  EXPECT_TRUE(sheet_widget->IsVisible());

  // Pump in order to trigger -[NSWindow endSheet:..], which will block while
  // the animation runs, then delete |sheet_widget|.
  EXPECT_TRUE([sheet_window delegate]);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE([sheet_window delegate]);
  [[NSNotificationCenter defaultCenter] removeObserver:observer];

  EXPECT_TRUE(widget_observer.widget_closed());
  EXPECT_TRUE([parent_close_button isEnabled]);

  [native_parent close];
}

// Tests behavior when closing a window that is a sheet, or that hosts a sheet,
// and reshowing a sheet on a window after the sheet was closed with -[NSWindow
// close].
TEST_F(NativeWidgetMacTest, CloseWithWindowModalSheet) {
  NSWindow* native_parent = MakeClosableTitledNativeParent();

  {
    Widget* sheet_widget = ShowWindowModalWidget(native_parent);
    EXPECT_TRUE(
        [sheet_widget->GetNativeWindow().GetNativeNSWindow() isVisible]);

    WidgetChangeObserver widget_observer(sheet_widget);

    // Test synchronous close (asynchronous close is tested above).
    sheet_widget->CloseNow();
    EXPECT_TRUE(widget_observer.widget_closed());

    // Spin the RunLoop to ensure the task that ends the modal session on
    // |native_parent| is executed. Otherwise |native_parent| will refuse to
    // show another sheet.
    base::RunLoop().RunUntilIdle();
  }

  {
    Widget* sheet_widget = ShowWindowModalWidget(native_parent);

    // Ensure the sheet wasn't blocked by a previous modal session.
    EXPECT_TRUE(
        [sheet_widget->GetNativeWindow().GetNativeNSWindow() isVisible]);

    WidgetChangeObserver widget_observer(sheet_widget);

    // Test native -[NSWindow close] on the sheet. Does not animate.
    [sheet_widget->GetNativeWindow().GetNativeNSWindow() close];
    EXPECT_TRUE(widget_observer.widget_closed());
    base::RunLoop().RunUntilIdle();
  }

  // Similar, but invoke -[NSWindow close] immediately after an asynchronous
  // Close(). This exercises a scenario where two tasks to end the sheet may be
  // posted. Experimentally (on 10.13) both tasks run, but the second will never
  // attempt to invoke the completion handler of the sheet message. (If it did,
  // it would be fine.)
  {
    Widget* sheet_widget = ShowWindowModalWidget(native_parent);
    NSWindow* sheet_window =
        sheet_widget->GetNativeWindow().GetNativeNSWindow();
    EXPECT_TRUE([sheet_window isVisible]);

    WidgetChangeObserver widget_observer(sheet_widget);
    sheet_widget->Close();  // Asynchronous. Can't be called after -close.
    EXPECT_FALSE(widget_observer.widget_closed());
    [sheet_window close];
    EXPECT_TRUE(widget_observer.widget_closed());
    base::RunLoop().RunUntilIdle();

    // Pretend both tasks ran fully.
    [sheet_window.parentWindow endSheet:sheet_window];
  }

  // Test -[NSWindow close] on the parent window.
  {
    Widget* sheet_widget = ShowWindowModalWidget(native_parent);
    EXPECT_TRUE(
        [sheet_widget->GetNativeWindow().GetNativeNSWindow() isVisible]);
    WidgetChangeObserver widget_observer(sheet_widget);

    [native_parent close];
    EXPECT_TRUE(widget_observer.widget_closed());
  }
}

// Test that SetVisibilityState() handles the bridge being destroyed during a
// modal sheet animation entered via parent_->OrderChildren(). A non-sheet
// child showing itself orders its parent's children, which can synchronously
// present a deferred sibling sheet and spin a nested run-loop.
TEST_F(NativeWidgetMacTest, SetVisibilityStateBridgeDestruction) {
  NSWindow* native_parent = MakeClosableTitledNativeParent();
  Widget* parent_widget =
      Widget::GetWidgetForNativeWindow(gfx::NativeWindow(native_parent));
  ASSERT_TRUE(parent_widget);

  // A deferred window-modal sheet on the parent. OrderChildren() will present
  // it via -[NSWindow beginSheet:], spinning a nested run-loop.
  Widget* sheet_widget = views::DialogDelegate::CreateDialogWidget(
      NativeWidgetMacTest::MakeModalDialog(ui::mojom::ModalType::kWindow),
      gfx::NativeWindow(), parent_widget->GetNativeView());
  BridgedNativeWidgetTestApi(sheet_widget).set_wants_to_be_visible(true);

  // A non-sheet sibling whose SetVisibilityState() will call
  // parent_->OrderChildren() and find the deferred sheet above.
  Widget* child_widget = views::DialogDelegate::CreateDialogWidget(
      NativeWidgetMacTest::MakeModalDialog(ui::mojom::ModalType::kChild),
      gfx::NativeWindow(), parent_widget->GetNativeView());
  remote_cocoa::NativeWidgetNSWindowBridge* child_bridge =
      BridgedNativeWidgetTestApi(child_widget).bridge();

  auto notification_received =
      base::MakeRefCounted<base::RefCountedData<bool>>(false);
  id observer = [[NSNotificationCenter defaultCenter]
      addObserverForName:NSWindowWillBeginSheetNotification
                  object:native_parent
                   queue:nil
              usingBlock:^(NSNotification* note) {
                notification_received->data = true;
                child_widget->CloseNow();
              }];

  child_bridge->SetVisibilityState(
      remote_cocoa::mojom::WindowVisibilityState::kShowAndActivateWindow);

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return notification_received->data; }));

  [[NSNotificationCenter defaultCenter] removeObserver:observer];
  [native_parent close];
}

// Exercise a scenario where the task posted in the asynchronous Close() could
// eventually complete on a destroyed NSWindowDelegate. Regression test for
// https://crbug.com/851376.
TEST_F(NativeWidgetMacTest, CloseWindowModalSheetWithoutSheetParent) {
  NSWindow* native_parent = MakeClosableTitledNativeParent();
  @autoreleasepool {
    Widget* sheet_widget = ShowWindowModalWidget(native_parent);
    NSWindow* sheet_window =
        sheet_widget->GetNativeWindow().GetNativeNSWindow();
    EXPECT_TRUE([sheet_window isVisible]);

    sheet_widget->Close();  // Asynchronous. Can't be called after -close.

    // Now there's a task to end the sheet in the message queue. But destroying
    // the NSWindowDelegate without _also_ posting a task that will _retain_ it
    // is hard. It _is_ possible for a -performSelector:afterDelay: already in
    // the queue to happen _after_ a PostTask posted now, but it's a very rare
    // occurrence. So to simulate it, we pretend the sheet isn't actually a
    // sheet by hiding its sheetParent. This avoids a task being posted that
    // would retain the delegate, but also puts |native_parent| into a weird
    // state.
    //
    // In fact, the "real" suspected trigger for this bug requires the PostTask
    // to still be posted, then run to completion, and to dealloc the delegate
    // it retains all before the -performSelector:afterDelay runs. That's the
    // theory anyway.
    //
    // In reality, it didn't seem possible for -sheetDidEnd: to be invoked twice
    // (AppKit would suppress it on subsequent calls to -[NSApp endSheet:] or
    // -[NSWindow endSheet:]), so if the PostTask were to run to completion, the
    // waiting -performSelector would always no- op. So this is actually testing
    // a hypothetical where the sheetParent may be somehow nil during teardown
    // (perhaps due to the parent window being further along in its teardown).
    EXPECT_TRUE([sheet_window sheetParent]);
    [sheet_window setValue:nil forKey:@"sheetParent"];
    EXPECT_FALSE([sheet_window sheetParent]);
    [sheet_window close];

    // To repro the crash, we need a dealloc to occur here on |sheet_widget|'s
    // NSWindowDelegate.
  }
  // Now there is still a task to end the sheet in the message queue, which
  // should not crash.
  base::RunLoop().RunUntilIdle();
  [native_parent close];
}

// Regression test for https://crbug.com/572474546. Calling Show() and
// Activate() on a window-modal sheet before the posted beginSheet: task runs
// must not invoke -[NSWindow beginSheet:completionHandler:] twice on the same
// sheet, which would corrupt AppKit's sheet state and leave a dangling sheet
// with a nil documentWindow after closing.
TEST_F(NativeWidgetMacTest, ShowAndActivateWindowModalSheet) {
  NSWindow* native_parent = MakeClosableTitledNativeParent();

  Widget* sheet_widget = views::DialogDelegate::CreateDialogWidget(
      MakeModalDialog(ui::mojom::ModalType::kWindow), gfx::NativeWindow(),
      gfx::NativeView(native_parent.contentView));
  NSWindow* sheet_window = sheet_widget->GetNativeWindow().GetNativeNSWindow();

  WidgetChangeObserver widget_observer(sheet_widget);
  sheet_widget->Show();
  sheet_widget->Activate();
  EXPECT_TRUE(base::test::RunUntil([&]() { return [sheet_window isVisible]; }));

  // Ensure any second task posted by Activate() has also executed.
  base::RunLoop flush_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();

  sheet_widget->Close();
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return widget_observer.widget_closed(); }));
  EXPECT_FALSE([native_parent attachedSheet]);

  [native_parent close];
}

// Test calls to Widget::ReparentNativeView() that result in a no-op on Mac.
TEST_F(NativeWidgetMacTest, NoopReparentNativeView) {
  NSWindow* parent = MakeBorderlessNativeParent();
  Widget* dialog = views::DialogDelegate::CreateDialogWidget(
      MakeModalDialog(ui::mojom::ModalType::kNone), gfx::NativeWindow(),
      gfx::NativeView(parent.contentView));
  NativeWidgetMacNSWindowHost* window_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          dialog->GetNativeWindow());

  EXPECT_EQ(window_host->parent()
                ->native_widget_mac()
                ->GetNativeWindow()
                .GetNativeNSWindow(),
            parent);
  Widget::ReparentNativeView(dialog->GetNativeView(),
                             gfx::NativeView(parent.contentView));
  EXPECT_EQ(window_host->parent()
                ->native_widget_mac()
                ->GetNativeWindow()
                .GetNativeNSWindow(),
            parent);

  [parent close];

  Widget* parent_widget = CreateTopLevelNativeWidget();
  parent = parent_widget->GetNativeWindow().GetNativeNSWindow();
  dialog = views::DialogDelegate::CreateDialogWidget(
      MakeModalDialog(ui::mojom::ModalType::kNone), gfx::NativeWindow(),
      gfx::NativeView(parent.contentView));
  window_host = NativeWidgetMacNSWindowHost::GetFromNativeWindow(
      dialog->GetNativeWindow());

  EXPECT_EQ(window_host->parent()
                ->native_widget_mac()
                ->GetNativeWindow()
                .GetNativeNSWindow(),
            parent);
  Widget::ReparentNativeView(dialog->GetNativeView(),
                             gfx::NativeView(parent.contentView));
  EXPECT_EQ(window_host->parent()
                ->native_widget_mac()
                ->GetNativeWindow()
                .GetNativeNSWindow(),
            parent);

  parent_widget->CloseNow();
}

// Attaches a child window to |parent| that checks its parent's delegate is
// cleared when the child is destroyed. This assumes the child is destroyed via
// destruction of its parent.
class ParentCloseMonitor : public WidgetObserver {
 public:
  explicit ParentCloseMonitor(Widget* parent) {
    child_widget_ = std::make_unique<Widget>();
    widget_observation_.Observe(child_widget_.get());
    Widget::InitParams init_params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                   Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    init_params.parent = parent->GetNativeView();
    init_params.bounds = gfx::Rect(100, 100, 100, 100);
    init_params.native_widget = CreatePlatformNativeWidgetImpl(
        child_widget_.get(), kStubCapture, nullptr);
    child_widget_->Init(std::move(init_params));
    child_widget_->Show();

    // NSWindow parent/child relationship should be established on Show() and
    // the parent should have a delegate. Retain the parent since it can't be
    // retrieved from the child while it is being destroyed.
    parent_nswindow_ =
        child_widget_->GetNativeWindow().GetNativeNSWindow().parentWindow;
    EXPECT_TRUE(parent_nswindow_);
    EXPECT_TRUE([parent_nswindow_ delegate]);
  }

  ParentCloseMonitor(const ParentCloseMonitor&) = delete;
  ParentCloseMonitor& operator=(const ParentCloseMonitor&) = delete;

  ~ParentCloseMonitor() override = default;

  void OnWidgetDestroying(Widget* child) override {
    // Upon a parent-triggered close, the NSWindow relationship will still exist
    // (it's removed just after OnWidgetDestroying() returns). The parent should
    // still be open (children are always closed first), but not have a delegate
    // (since it is being torn down).
    EXPECT_TRUE([child->GetNativeWindow().GetNativeNSWindow() parentWindow]);
    EXPECT_TRUE([parent_nswindow_ isVisible]);
    EXPECT_FALSE([parent_nswindow_ delegate]);

    EXPECT_FALSE(DidChildClose());
  }

  void OnWidgetDestroyed(Widget* child) override {
    EXPECT_FALSE([child->GetNativeWindow().GetNativeNSWindow() parentWindow]);
    EXPECT_TRUE([parent_nswindow_ isVisible]);
    EXPECT_FALSE([parent_nswindow_ delegate]);

    EXPECT_FALSE(DidChildClose());
    widget_observation_.Reset();
  }

  bool DidChildClose() const { return !widget_observation_.IsObserving(); }

 private:
  NSWindow* __strong parent_nswindow_;
  std::unique_ptr<Widget> child_widget_;
  base::ScopedObservation<Widget, WidgetObserver> widget_observation_{this};
};

// Ensures when a parent window is destroyed, and triggers its child windows to
// be closed, that the child windows (via AppKit) do not attempt to call back
// into the parent, whilst it's in the process of being destroyed.
TEST_F(NativeWidgetMacTest, NoParentDelegateDuringTeardown) {
  // First test "normal" windows and AppKit close.
  {
    Widget* parent = CreateTopLevelPlatformWidget();
    parent->SetBounds(gfx::Rect(100, 100, 300, 200));
    parent->Show();
    ParentCloseMonitor monitor(parent);
    [parent->GetNativeWindow().GetNativeNSWindow() close];
    EXPECT_TRUE(monitor.DidChildClose());
  }

  // Test the Widget::CloseNow() flow.
  {
    Widget* parent = CreateTopLevelPlatformWidget();
    parent->SetBounds(gfx::Rect(100, 100, 300, 200));
    parent->Show();
    ParentCloseMonitor monitor(parent);
    parent->CloseNow();
    EXPECT_TRUE(monitor.DidChildClose());
  }

  // Test the WIDGET_OWNS_NATIVE_WIDGET flow.
  {
    auto parent = std::make_unique<Widget>();
    Widget::InitParams params =
        CreateParams(Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    params.bounds = gfx::Rect(100, 100, 300, 200);
    parent->Init(std::move(params));
    parent->Show();

    ParentCloseMonitor monitor(parent.get());
    parent.reset();
    EXPECT_TRUE(monitor.DidChildClose());
  }

  // Test the CLIENT_OWNS_WIDGET flow.
  {
    auto parent = std::make_unique<Widget>();
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    params.bounds = gfx::Rect(100, 100, 300, 200);
    parent->Init(std::move(params));
    parent->Show();

    ParentCloseMonitor monitor(parent.get());
    parent->CloseNow();
    EXPECT_TRUE(monitor.DidChildClose());
  }
}

// Tests Cocoa properties that should be given to particular widget types.
TEST_F(NativeWidgetMacTest, NativeProperties) {
  // Create a regular widget (TYPE_WINDOW).
  Widget* regular_widget = CreateTopLevelNativeWidget();
  EXPECT_TRUE([regular_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeKeyWindow]);
  EXPECT_TRUE([regular_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeMainWindow]);

  // Disabling activation should prevent key and main status.
  regular_widget->widget_delegate()->SetCanActivate(false);
  EXPECT_FALSE([regular_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeKeyWindow]);
  EXPECT_FALSE([regular_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeMainWindow]);

  // Create a dialog widget (also TYPE_WINDOW), but with a DialogDelegate.
  Widget* dialog_widget = views::DialogDelegate::CreateDialogWidget(
      MakeModalDialog(ui::mojom::ModalType::kChild), gfx::NativeWindow(),
      regular_widget->GetNativeView());
  EXPECT_TRUE([dialog_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeKeyWindow]);
  // Dialogs shouldn't take main status away from their parent.
  EXPECT_FALSE([dialog_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeMainWindow]);

  // Create a bubble widget (with a parent): also shouldn't get main.
  BubbleDialogDelegateView* bubble_view = new SimpleBubbleView();
  bubble_view->set_parent_window(regular_widget->GetNativeView());
  Widget* bubble_widget = BubbleDialogDelegateView::CreateBubble(bubble_view);
  EXPECT_TRUE([bubble_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeKeyWindow]);
  EXPECT_FALSE([bubble_widget->GetNativeWindow().GetNativeNSWindow()
      canBecomeMainWindow]);
  EXPECT_EQ(NSWindowCollectionBehaviorTransient,
            [bubble_widget->GetNativeWindow().GetNativeNSWindow()
                collectionBehavior] &
                NSWindowCollectionBehaviorTransient);

  regular_widget->CloseNow();
}

class CustomTitleWidgetDelegate : public WidgetDelegate {
 public:
  explicit CustomTitleWidgetDelegate(Widget* widget) : widget_(widget) {}

  CustomTitleWidgetDelegate(const CustomTitleWidgetDelegate&) = delete;
  CustomTitleWidgetDelegate& operator=(const CustomTitleWidgetDelegate&) =
      delete;

  void set_title(const std::u16string& title) { title_ = title; }
  void set_should_show_title(bool show) { should_show_title_ = show; }

  // WidgetDelegate:
  std::u16string GetWindowTitle() const override { return title_; }
  bool ShouldShowWindowTitle() const override { return should_show_title_; }
  Widget* GetWidget() override { return widget_; }
  const Widget* GetWidget() const override { return widget_; }

 private:
  raw_ptr<Widget> widget_;
  std::u16string title_;
  bool should_show_title_ = true;
};

// Test calls to invalidate the shadow when composited frames arrive.
TEST_F(NativeWidgetMacTest, InvalidateShadow) {
  NativeWidgetMacTestWindow* window;
  const gfx::Rect rect(0, 0, 100, 200);
  Widget::InitParams init_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  init_params.bounds = rect;
  Widget* widget = CreateWidgetWithTestWindow(std::move(init_params), &window);

  // Simulate the initial paint.
  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(rect.size());

  // Default is an opaque window, so shadow doesn't need to be invalidated.
  EXPECT_EQ(0, [window invalidateShadowCount]);
  widget->CloseNow();

  init_params.opacity = Widget::InitParams::WindowOpacity::kTranslucent;
  widget = CreateWidgetWithTestWindow(std::move(init_params), &window);

  // First paint on a translucent window needs to invalidate the shadow. Once.
  EXPECT_EQ(0, [window invalidateShadowCount]);
  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(rect.size());
  EXPECT_EQ(1, [window invalidateShadowCount]);
  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(rect.size());
  EXPECT_EQ(1, [window invalidateShadowCount]);

  // Resizing the window also needs to trigger a shadow invalidation.
  [window setContentSize:NSMakeSize(123, 456)];
  // A "late" frame swap at the old size should do nothing.
  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(rect.size());
  EXPECT_EQ(1, [window invalidateShadowCount]);

  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(gfx::Size(123, 456));
  EXPECT_EQ(2, [window invalidateShadowCount]);
  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(gfx::Size(123, 456));
  EXPECT_EQ(2, [window invalidateShadowCount]);

  // Hiding the window does not require shadow invalidation.
  widget->Hide();
  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(gfx::Size(123, 456));
  EXPECT_EQ(2, [window invalidateShadowCount]);

  // Showing a translucent window after hiding it, should trigger shadow
  // invalidation.
  widget->Show();
  BridgedNativeWidgetTestApi(window).SimulateFrameSwap(gfx::Size(123, 456));
  EXPECT_EQ(3, [window invalidateShadowCount]);

  widget->CloseNow();
}

// Test that the contentView opacity corresponds to the window type and reflects
// dynamic changes to the hosting window's opacity after creation.
TEST_F(NativeWidgetMacTest, ContentOpacity) {
  NativeWidgetMacTestWindow* window;
  Widget::InitParams init_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW_FRAMELESS);

  EXPECT_EQ(init_params.opacity, Widget::InitParams::WindowOpacity::kInferred);
  Widget* widget = CreateWidgetWithTestWindow(std::move(init_params), &window);

  // Infer should default to opaque on Mac.
  EXPECT_TRUE([[window contentView] isOpaque]);
  widget->CloseNow();

  init_params.opacity = Widget::InitParams::WindowOpacity::kTranslucent;
  widget = CreateWidgetWithTestWindow(std::move(init_params), &window);
  EXPECT_FALSE([[window contentView] isOpaque]);

  // Updating the NSWindow opaqueness directly should dynamically update the
  // contentView's isOpaque reporting.
  [window setOpaque:YES];
  EXPECT_TRUE([[window contentView] isOpaque]);
  widget->CloseNow();

  // Test opaque explicitly.
  init_params.opacity = Widget::InitParams::WindowOpacity::kOpaque;
  widget = CreateWidgetWithTestWindow(std::move(init_params), &window);
  EXPECT_TRUE([[window contentView] isOpaque]);
  widget->CloseNow();
}

// Test the expected result of GetWorkAreaBoundsInScreen().
TEST_F(NativeWidgetMacTest, GetWorkAreaBoundsInScreen) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);

  // This is relative to the top-left of the primary screen, so unless the bot's
  // display is smaller than 400x300, the window will be wholly contained there.
  params.bounds = gfx::Rect(100, 100, 300, 200);
  widget.Init(std::move(params));
  widget.Show();
  NSRect expected = [[[NSScreen screens] firstObject] visibleFrame];
  NSRect actual = gfx::ScreenRectToNSRect(widget.GetWorkAreaBoundsInScreen());
  EXPECT_FALSE(NSIsEmptyRect(actual));
  EXPECT_NSEQ(expected, actual);

  [widget.GetNativeWindow().GetNativeNSWindow() close];
  actual = gfx::ScreenRectToNSRect(widget.GetWorkAreaBoundsInScreen());
  EXPECT_TRUE(NSIsEmptyRect(actual));
}

// Test that Widget opacity can be changed.
TEST_F(NativeWidgetMacTest, ChangeOpacity) {
  Widget* widget = CreateTopLevelPlatformWidget();
  NSWindow* ns_window = widget->GetNativeWindow().GetNativeNSWindow();

  CGFloat old_opacity = [ns_window alphaValue];
  widget->SetOpacity(.7f);
  EXPECT_NE(old_opacity, [ns_window alphaValue]);
  EXPECT_DOUBLE_EQ(.7f, [ns_window alphaValue]);

  widget->CloseNow();
}


// Ensure traversing NSView focus correctly updates the views::FocusManager.
TEST_F(NativeWidgetMacTest, ChangeFocusOnChangeFirstResponder) {
  Widget* widget = CreateTopLevelPlatformWidget();
  widget->GetRootView()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  widget->Show();

  NSView* child_view = [[FocusableTestNSView alloc]
      initWithFrame:[widget->GetNativeView().GetNativeNSView() bounds]];
  [widget->GetNativeView().GetNativeNSView() addSubview:child_view];
  EXPECT_TRUE([child_view acceptsFirstResponder]);
  EXPECT_TRUE(widget->GetRootView()->IsFocusable());

  FocusManager* manager = widget->GetFocusManager();
  manager->SetFocusedView(widget->GetRootView());
  EXPECT_EQ(manager->GetFocusedView(), widget->GetRootView());

  [widget->GetNativeWindow().GetNativeNSWindow() makeFirstResponder:child_view];
  EXPECT_FALSE(manager->GetFocusedView());

  [widget->GetNativeWindow().GetNativeNSWindow()
      makeFirstResponder:widget->GetNativeView().GetNativeNSView()];
  EXPECT_EQ(manager->GetFocusedView(), widget->GetRootView());

  widget->CloseNow();
}

// Test two kinds of widgets to re-parent.
TEST_F(NativeWidgetMacTest, ReparentNativeViewTypes) {
  auto toplevel1 = std::make_unique<Widget>();
  Widget::InitParams toplevel_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  toplevel1->Init(std::move(toplevel_params));
  toplevel1->Show();

  auto toplevel2 = std::make_unique<Widget>();
  toplevel_params = CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                 Widget::InitParams::TYPE_POPUP);
  toplevel2->Init(std::move(toplevel_params));
  toplevel2->Show();

  auto child = std::make_unique<Widget>();
  Widget::InitParams child_params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_CONTROL);
  child->Init(std::move(child_params));
  child->Show();

  Widget::ReparentNativeView(child->GetNativeView(),
                             toplevel1->GetNativeView());
  EXPECT_EQ([child->GetNativeWindow().GetNativeNSWindow() parentWindow],
            [toplevel1->GetNativeView().GetNativeNSView() window]);

  Widget::ReparentNativeView(child->GetNativeView(),
                             toplevel2->GetNativeView());
  EXPECT_EQ([child->GetNativeWindow().GetNativeNSWindow() parentWindow],
            [toplevel2->GetNativeView().GetNativeNSView() window]);

  Widget::ReparentNativeView(toplevel2->GetNativeView(),
                             toplevel1->GetNativeView());
  EXPECT_EQ([toplevel2->GetNativeWindow().GetNativeNSWindow() parentWindow],
            [toplevel1->GetNativeView().GetNativeNSView() window]);
}

// Test class for Full Keyboard Access related tests.
class NativeWidgetMacFullKeyboardAccessTest : public NativeWidgetMacTest {
 public:
  NativeWidgetMacFullKeyboardAccessTest() = default;

 protected:
  // testing::Test:
  void SetUp() override {
    NativeWidgetMacTest::SetUp();

    widget_ = CreateTopLevelPlatformWidget();
    widget_->Show();
  }

  void TearDown() override {
    widget_.ExtractAsDangling()->CloseNow();
    NativeWidgetMacTest::TearDown();
  }

  remote_cocoa::NativeWidgetNSWindowBridge* bridge() {
    return NativeWidgetMacNSWindowHost::GetFromNativeWindow(
               widget_->GetNativeWindow())
        ->GetInProcessNSWindowBridge();
  }

  static ui::test::ScopedFakeFullKeyboardAccess* fake_full_keyboard_access() {
    return ui::test::ScopedFakeFullKeyboardAccess::GetInstance();
  }

  raw_ptr<Widget> widget_ = nullptr;
};

// Ensure that calling SetSize doesn't change the origin.
TEST_F(NativeWidgetMacTest, SetSizeDoesntChangeOrigin) {
  Widget* parent = CreateTopLevelFramelessPlatformWidget();
  gfx::Rect parent_rect(100, 100, 400, 200);
  parent->SetBounds(parent_rect);

  // Popup children specify their bounds relative to their parent window.
  Widget* child_control = new Widget;
  gfx::Rect child_control_rect(50, 70, 300, 100);
  {
    Widget::InitParams params(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                              Widget::InitParams::TYPE_CONTROL);
    params.parent = parent->GetNativeView();
    params.bounds = child_control_rect;
    child_control->Init(std::move(params));
    child_control->SetContentsView(new View);
  }

  // Window children specify their bounds in screen coords.
  Widget* child_window = new Widget;
  gfx::Rect child_window_rect(110, 90, 200, 50);
  {
    Widget::InitParams params(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                              Widget::InitParams::TYPE_WINDOW);
    params.parent = parent->GetNativeView();
    params.bounds = child_window_rect;
    child_window->Init(std::move(params));
  }

  // Sanity-check the initial bounds. Note that the CONTROL should be offset by
  // the parent's origin.
  EXPECT_EQ(parent->GetWindowBoundsInScreen(), parent_rect);
  EXPECT_EQ(
      child_control->GetWindowBoundsInScreen(),
      gfx::Rect(child_control_rect.origin() + parent_rect.OffsetFromOrigin(),
                child_control_rect.size()));
  EXPECT_EQ(child_window->GetWindowBoundsInScreen(), child_window_rect);

  // Update the size, but not the origin.
  parent_rect.set_size(gfx::Size(505, 310));
  parent->SetSize(parent_rect.size());
  child_control_rect.set_size(gfx::Size(256, 102));
  child_control->SetSize(child_control_rect.size());
  child_window_rect.set_size(gfx::Size(172, 96));
  child_window->SetSize(child_window_rect.size());

  // Ensure that the origin didn't change.
  EXPECT_EQ(parent->GetWindowBoundsInScreen(), parent_rect);
  EXPECT_EQ(
      child_control->GetWindowBoundsInScreen(),
      gfx::Rect(child_control_rect.origin() + parent_rect.OffsetFromOrigin(),
                child_control_rect.size()));
  EXPECT_EQ(child_window->GetWindowBoundsInScreen(), child_window_rect);

  parent->CloseNow();
}

// Tests that tooltip widgets get the correct accessibility role so that they're
// not announced as windows by VoiceOver.
TEST_F(NativeWidgetMacTest, AccessibilityRole) {
  {
    NativeWidgetMacTestWindow* window;

    Widget::InitParams init_params =
        CreateParams(Widget::InitParams::TYPE_WINDOW);
    Widget* widget =
        CreateWidgetWithTestWindow(std::move(init_params), &window);
    ASSERT_EQ([window accessibilityRole], NSAccessibilityWindowRole);
    widget->CloseNow();
  }
  {
    NativeWidgetMacTestWindow* window;

    Widget::InitParams init_params =
        CreateParams(Widget::InitParams::TYPE_TOOLTIP);
    Widget* widget =
        CreateWidgetWithTestWindow(std::move(init_params), &window);
    ASSERT_EQ([window accessibilityRole], NSAccessibilityHelpTagRole);
    widget->CloseNow();
  }
}

// Test that updateFullKeyboardAccess method on BridgedContentView correctly
// sets the keyboard accessibility mode on the associated focus manager.
TEST_F(NativeWidgetMacFullKeyboardAccessTest, FullKeyboardToggle) {
  EXPECT_TRUE(widget_->GetFocusManager()->keyboard_accessible());
  fake_full_keyboard_access()->set_full_keyboard_access_state(false);
  [bridge()->ns_view() updateFullKeyboardAccess];
  EXPECT_FALSE(widget_->GetFocusManager()->keyboard_accessible());
  fake_full_keyboard_access()->set_full_keyboard_access_state(true);
  [bridge()->ns_view() updateFullKeyboardAccess];
  EXPECT_TRUE(widget_->GetFocusManager()->keyboard_accessible());
}

// Test that a Widget's associated FocusManager is initialized with the correct
// keyboard accessibility value.
TEST_F(NativeWidgetMacFullKeyboardAccessTest, Initialization) {
  EXPECT_TRUE(widget_->GetFocusManager()->keyboard_accessible());

  fake_full_keyboard_access()->set_full_keyboard_access_state(false);
  Widget* widget2 = CreateTopLevelPlatformWidget();
  EXPECT_FALSE(widget2->GetFocusManager()->keyboard_accessible());
  widget2->CloseNow();
}

// Test that the correct keyboard accessibility mode is set when the window
// becomes active.
TEST_F(NativeWidgetMacFullKeyboardAccessTest, Activation) {
  EXPECT_TRUE(widget_->GetFocusManager()->keyboard_accessible());

  widget_->Hide();
  fake_full_keyboard_access()->set_full_keyboard_access_state(false);
  // [bridge()->ns_view() updateFullKeyboardAccess] is not explicitly called
  // since we may not receive full keyboard access toggle notifications when our
  // application is inactive.

  widget_->Show();
  EXPECT_FALSE(widget_->GetFocusManager()->keyboard_accessible());

  widget_->Hide();
  fake_full_keyboard_access()->set_full_keyboard_access_state(true);

  widget_->Show();
  EXPECT_TRUE(widget_->GetFocusManager()->keyboard_accessible());
}

class NativeWidgetMacViewsOrderTest : public WidgetTest {
 public:
  NativeWidgetMacViewsOrderTest()
      : widget_(nullptr), native_host_parent_(nullptr) {}

  NativeWidgetMacViewsOrderTest(const NativeWidgetMacViewsOrderTest&) = delete;
  NativeWidgetMacViewsOrderTest& operator=(
      const NativeWidgetMacViewsOrderTest&) = delete;

 protected:
  class NativeHostHolder {
   public:
    static std::unique_ptr<NativeHostHolder> CreateAndAddToParent(
        View* parent) {
      std::unique_ptr<NativeHostHolder> holder(new NativeHostHolder(
          parent->AddChildView(std::make_unique<NativeViewHost>())));
      holder->host()->Attach(gfx::NativeView(holder->view()));
      return holder;
    }

    NativeHostHolder(const NativeHostHolder&) = delete;
    NativeHostHolder& operator=(const NativeHostHolder&) = delete;

    NSView* view() const { return view_; }
    NativeViewHost* host() const { return host_; }

   private:
    explicit NativeHostHolder(NativeViewHost* host)
        : host_(host), view_([[NSView alloc] init]) {}

    const raw_ptr<NativeViewHost> host_;
    NSView* __strong view_;
  };

  // testing::Test:
  void SetUp() override {
    WidgetTest::SetUp();

    widget_ = CreateTopLevelPlatformWidget();

    starting_subviews_ =
        [widget_->GetNativeView().GetNativeNSView().subviews copy];

    native_host_parent_ = new View();
    widget_->GetContentsView()->AddChildViewRaw(native_host_parent_.get());

    const size_t kNativeViewCount = 3;
    for (size_t i = 0; i < kNativeViewCount; ++i) {
      hosts_.push_back(
          NativeHostHolder::CreateAndAddToParent(native_host_parent_));
    }
    EXPECT_EQ(kNativeViewCount, native_host_parent_->children().size());
    EXPECT_NSEQ([widget_->GetNativeView().GetNativeNSView() subviews],
                ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
                  hosts_[0]->view(), hosts_[1]->view(), hosts_[2]->view()
                ]]));
  }

  void TearDown() override {
    hosts_.clear();
    native_host_parent_ = nullptr;
    widget_.ExtractAsDangling()->CloseNow();
    WidgetTest::TearDown();
  }

  NSView* GetContentNativeView() {
    return widget_->GetNativeView().GetNativeNSView();
  }

  NSArray<NSView*>* GetStartingSubviews() { return starting_subviews_; }

  raw_ptr<Widget> widget_ = nullptr;
  raw_ptr<View> native_host_parent_ = nullptr;
  std::vector<std::unique_ptr<NativeHostHolder>> hosts_;
  NSArray<NSView*>* __strong starting_subviews_;
};

// Test that NativeViewHost::Attach()/Detach() method saves the NativeView
// z-order.
TEST_F(NativeWidgetMacViewsOrderTest, NativeViewAttached) {
  NativeHostHolder* second_host = hosts_[1].get();
  second_host->host()->Detach();
  EXPECT_NSEQ([GetContentNativeView() subviews],
              ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
                hosts_[0]->view(), hosts_[2]->view()
              ]]));

  second_host->host()->Attach(gfx::NativeView(second_host->view()));
  EXPECT_NSEQ([GetContentNativeView() subviews],
              ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
                hosts_[0]->view(), hosts_[1]->view(), hosts_[2]->view()
              ]]));
}

// Tests that NativeViews order changes according to views::View hierarchy.
TEST_F(NativeWidgetMacViewsOrderTest, ReorderViews) {
  native_host_parent_->ReorderChildView(hosts_[2]->host(), 1);
  EXPECT_NSEQ([GetContentNativeView() subviews],
              ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
                hosts_[0]->view(), hosts_[2]->view(), hosts_[1]->view()
              ]]));

  native_host_parent_->RemoveChildView(hosts_[2]->host());
  EXPECT_NSEQ([GetContentNativeView() subviews],
              ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
                hosts_[0]->view(), hosts_[1]->view()
              ]]));

  View* new_parent = new View();
  native_host_parent_->RemoveChildView(hosts_[1]->host());
  native_host_parent_->AddChildViewRaw(new_parent);
  new_parent->AddChildViewRaw(hosts_[1]->host());
  new_parent->AddChildViewRaw(hosts_[2]->host());
  EXPECT_NSEQ([GetContentNativeView() subviews],
              ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
                hosts_[0]->view(), hosts_[1]->view(), hosts_[2]->view()
              ]]));

  native_host_parent_->ReorderChildView(new_parent, 0);
  EXPECT_NSEQ([GetContentNativeView() subviews],
              ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
                hosts_[1]->view(), hosts_[2]->view(), hosts_[0]->view()
              ]]));
}

// Test that unassociated native views stay on top after reordering.
TEST_F(NativeWidgetMacViewsOrderTest, UnassociatedViewsIsAbove) {
  NSView* child_view = [[NSView alloc] init];
  [GetContentNativeView() addSubview:child_view];
  EXPECT_NSEQ(
      [GetContentNativeView() subviews],
      ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
        hosts_[0]->view(), hosts_[1]->view(), hosts_[2]->view(), child_view
      ]]));

  native_host_parent_->ReorderChildView(hosts_[2]->host(), 1);
  EXPECT_NSEQ(
      [GetContentNativeView() subviews],
      ([GetStartingSubviews() arrayByAddingObjectsFromArray:@[
        hosts_[0]->view(), hosts_[2]->view(), hosts_[1]->view(), child_view
      ]]));
}

namespace {

// Returns an array of NSTouchBarItemIdentifier (i.e. NSString), extracted from
// the principal of |view|'s touch bar, which must be a NSGroupTouchBarItem.
// Also verifies that the touch bar's delegate returns non-nil for all items.
NSArray* ExtractTouchBarGroupIdentifiers(NSView* view) {
  NSArray* result = nil;
  NSTouchBar* touch_bar = [view touchBar];
  NSTouchBarItemIdentifier principal = [touch_bar principalItemIdentifier];
  EXPECT_TRUE(principal);
  NSGroupTouchBarItem* group = base::apple::ObjCCastStrict<NSGroupTouchBarItem>(
      [[touch_bar delegate] touchBar:touch_bar
               makeItemForIdentifier:principal]);
  EXPECT_TRUE(group);
  NSTouchBar* nested_touch_bar = [group groupTouchBar];
  result = [nested_touch_bar itemIdentifiers];

  for (NSTouchBarItemIdentifier item in result) {
    EXPECT_TRUE([[touch_bar delegate] touchBar:nested_touch_bar
                         makeItemForIdentifier:item]);
  }

  return result;
}

}  // namespace

// Test TouchBar integration.
TEST_F(NativeWidgetMacTest, TouchBar) {
  DialogDelegate* delegate = MakeModalDialog(ui::mojom::ModalType::kNone);
  views::DialogDelegate::CreateDialogWidget(delegate, gfx::NativeWindow(),
                                            gfx::NativeView());
  NSView* content =
      [delegate->GetWidget()->GetNativeWindow().GetNativeNSWindow()
          contentView];

  // Constants from bridged_content_view_touch_bar.mm.
  NSString* const kTouchBarOKId = @"com.google.chrome-OK";
  NSString* const kTouchBarCancelId = @"com.google.chrome-CANCEL";

  EXPECT_TRUE(content);
  EXPECT_TRUE(delegate->GetOkButton());
  EXPECT_TRUE(delegate->GetCancelButton());

  NSTouchBar* touch_bar = [content touchBar];
  EXPECT_TRUE([touch_bar delegate]);
  EXPECT_TRUE([[touch_bar delegate] touchBar:touch_bar
                       makeItemForIdentifier:kTouchBarOKId]);
  EXPECT_TRUE([[touch_bar delegate] touchBar:touch_bar
                       makeItemForIdentifier:kTouchBarCancelId]);

  NSString* principal = [touch_bar principalItemIdentifier];
  EXPECT_NSEQ(@"com.google.chrome-DIALOG-BUTTONS-GROUP", principal);
  EXPECT_NSEQ((@[ kTouchBarCancelId, kTouchBarOKId ]),
              ExtractTouchBarGroupIdentifiers(content));

  // Ensure the touchBar is recreated by comparing pointers.

  // Remove the cancel button.
  delegate->SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk));
  delegate->DialogModelChanged();
  EXPECT_TRUE(delegate->GetOkButton());
  EXPECT_FALSE(delegate->GetCancelButton());

  NSTouchBar* new_touch_bar = [content touchBar];
  EXPECT_NSNE(touch_bar, new_touch_bar);
  EXPECT_NSEQ((@[ kTouchBarOKId ]), ExtractTouchBarGroupIdentifiers(content));

  delegate->GetWidget()->CloseNow();
}

TEST_F(NativeWidgetMacTest, InitCallback) {
  NativeWidget* observed_native_widget = nullptr;
  const auto callback = base::BindRepeating(
      [](NativeWidget** observed, NativeWidgetMac* native_widget) {
        *observed = native_widget;
      },
      &observed_native_widget);
  auto subscription =
      NativeWidgetMac::RegisterInitNativeWidgetCallback(callback);

  Widget* widget_a = CreateTopLevelPlatformWidget();
  EXPECT_EQ(observed_native_widget, widget_a->native_widget());
  Widget* widget_b = CreateTopLevelPlatformWidget();
  EXPECT_EQ(observed_native_widget, widget_b->native_widget());

  subscription = {};
  observed_native_widget = nullptr;
  Widget* widget_c = CreateTopLevelPlatformWidget();
  // The original callback from above should no longer be firing.
  EXPECT_EQ(observed_native_widget, nullptr);

  widget_a->CloseNow();
  widget_b->CloseNow();
  widget_c->CloseNow();
}

TEST_F(NativeWidgetMacTest, FocusManagerChangeOnReparentNativeView) {
  WidgetAutoclosePtr toplevel(CreateTopLevelPlatformWidget());
  Widget* child = CreateChildPlatformWidget(toplevel->GetNativeView());
  WidgetAutoclosePtr target_toplevel(CreateTopLevelPlatformWidget());
  EXPECT_EQ(child->GetFocusManager(), toplevel->GetFocusManager());
  EXPECT_NE(child->GetFocusManager(), target_toplevel->GetFocusManager());
  NativeWidgetMac* child_native_widget =
      static_cast<NativeWidgetMac*>(child->native_widget());
  EXPECT_EQ(GetFocusManager(child_native_widget), child->GetFocusManager());

  Widget::ReparentNativeView(child->GetNativeView(),
                             target_toplevel->GetNativeView());
  EXPECT_EQ(child->GetFocusManager(), target_toplevel->GetFocusManager());
  EXPECT_NE(child->GetFocusManager(), toplevel->GetFocusManager());
  EXPECT_EQ(GetFocusManager(child_native_widget), child->GetFocusManager());
}

TEST_F(NativeWidgetMacTest,
       CorrectZOrderForMenuTypeWhenParamsZOrderHasNoValue) {
  NativeWidgetMacTestWindow* parent_window;
  NativeWidgetMacTestWindow* child_window;

  Widget::InitParams init_params_parent =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  Widget* parent =
      CreateWidgetWithTestWindow(std::move(init_params_parent), &parent_window);

  Widget::InitParams init_params_child =
      CreateParams(Widget::InitParams::TYPE_MENU);
  init_params_child.parent = parent->GetNativeView();
  Widget* child =
      CreateWidgetWithTestWindow(std::move(init_params_child), &child_window);

  EXPECT_NE(nil, child_window.parentWindow);
  EXPECT_EQ(parent_window, child_window.parentWindow);

  parent->Show();
  child->Show();

  // Ensure that the child widget has kFloatingWindow z_order, when
  // params.z_order is not specified for a widget of menu type.
  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow, child->GetZOrderLevel());

  parent->CloseNow();
}

// Tests behavior of window-modal dialogs, displayed as sheets.
TEST_F(NativeWidgetMacTest, OnWidgetWindowModalVisibilityChanged) {
  WidgetAutoclosePtr parent_widget(CreateTopLevelPlatformWidget());
  parent_widget->Show();
  NSWindow* parent_nswindow =
      parent_widget->GetNativeWindow().GetNativeNSWindow();

  testing::NiceMock<WidgetModalVisibilityObserver> observer;
  base::ScopedObservation<Widget, WidgetObserver> observation(&observer);
  observation.Observe(parent_widget.get());

  NSRect frame = NSMakeRect(0, 0, 200, 100);
  NSWindow* sheet_nswindow =
      [[NSWindow alloc] initWithContentRect:frame
                                  styleMask:NSWindowStyleMaskTitled
                                    backing:NSBackingStoreBuffered
                                      defer:NO];

  EXPECT_CALL(observer,
              OnWidgetWindowModalVisibilityChanged(parent_widget.get(), true));
  [parent_nswindow beginSheet:sheet_nswindow completionHandler:nil];
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer,
              OnWidgetWindowModalVisibilityChanged(parent_widget.get(), false));
  [parent_nswindow endSheet:sheet_nswindow];
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return parent_nswindow.attachedSheet == nil; }));
}

// Tests that CenterWindow centers a child window over its parent.
TEST_F(NativeWidgetMacTest, CenterWindowWithParent) {
  NativeWidgetMacTestWindow* parent_window;
  Widget::InitParams parent_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  parent_params.bounds = gfx::Rect(100, 100, 400, 300);
  Widget* parent =
      CreateWidgetWithTestWindow(std::move(parent_params), &parent_window);

  auto child = std::make_unique<Widget>();
  Widget::InitParams child_params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW);
  child_params.parent = parent->GetNativeView();
  child->Init(std::move(child_params));

  gfx::Size child_size(100, 80);
  child->CenterWindow(child_size);

  gfx::Rect parent_bounds = parent->GetWindowBoundsInScreen();
  gfx::Rect child_bounds = child->GetWindowBoundsInScreen();
  EXPECT_EQ(parent_bounds.CenterPoint(), child_bounds.CenterPoint());

  parent->CloseNow();
}

// Tests that CenterWindow clamps the child window to the visible screen area
// when the parent is partially off-screen.
TEST_F(NativeWidgetMacTest, CenterWindowClampsToScreen) {
  NSScreen* screen = [NSScreen mainScreen];
  NSRect visible_frame = [screen visibleFrame];
  gfx::Rect screen_bounds = gfx::ScreenRectFromNSRect(visible_frame);

  // Position the parent at the bottom-right corner, partially off-screen.
  gfx::Rect parent_bounds(screen_bounds.right() - 100, screen_bounds.y() - 100,
                          400, 300);

  NativeWidgetMacTestWindow* parent_window;
  Widget::InitParams parent_params =
      CreateParams(Widget::InitParams::TYPE_WINDOW);
  parent_params.bounds = parent_bounds;
  Widget* parent =
      CreateWidgetWithTestWindow(std::move(parent_params), &parent_window);

  auto child = std::make_unique<Widget>();
  Widget::InitParams child_params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW);
  child_params.parent = parent->GetNativeView();
  child->Init(std::move(child_params));

  gfx::Size child_size(200, 150);
  child->CenterWindow(child_size);

  // The child window should be clamped within the visible screen area.
  gfx::Rect child_bounds = child->GetWindowBoundsInScreen();
  EXPECT_TRUE(screen_bounds.Contains(child_bounds))
      << "Child bounds " << child_bounds.ToString()
      << " should be within screen bounds " << screen_bounds.ToString();

  parent->CloseNow();
}

// Tests that CenterWindow centers a window without a parent in the work area of
// its display, and sizes its content area to the requested size.
TEST_F(NativeWidgetMacTest, CenterWindowWithoutParent) {
  Widget* widget = CreateTopLevelPlatformWidget();
  const gfx::Size content_size(300, 200);
  widget->CenterWindow(content_size);
  EXPECT_EQ(content_size, widget->GetClientAreaBoundsInScreen().size());

  const gfx::Rect bounds = widget->GetWindowBoundsInScreen();
  EXPECT_EQ(gfx::ScreenRectFromNSRect(
                widget->GetNativeWindow().GetNativeNSWindow().frame),
            bounds);
  const gfx::Rect work_area =
      display::Screen::Get()->GetDisplayMatching(bounds).work_area();
  EXPECT_EQ(work_area.CenterPoint(), bounds.CenterPoint());

  widget->CloseNow();
}

namespace {

class NoopEventMonitorClient : public NativeWidgetMacEventMonitor::Client {
 public:
  void NativeWidgetMacEventMonitorOnEvent(ui::Event*, bool, bool*) override {}
};

}  // namespace

// Destroying an event monitor while the host's bridge is gone but the host is
// still alive must not dereference the null mojo interface. This reproduces the
// teardown window in ~NativeWidgetMacNSWindowHost where the bridge has been
// cleared but weak_factory_ is still valid.
TEST_F(NativeWidgetMacTest, RemoveEventMonitorAfterBridgeGone) {
  Widget* widget = CreateTopLevelPlatformWidget();
  widget->Show();
  NativeWidgetMacNSWindowHost* host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget->GetNativeWindow());
  ASSERT_TRUE(host);
  ASSERT_TRUE(host->GetNSWindowMojo());

  NoopEventMonitorClient client;
  std::unique_ptr<NativeWidgetMacEventMonitor> monitor =
      host->AddEventMonitor(&client);
  ASSERT_TRUE(monitor);

  auto bridge = BridgedNativeWidgetTestApi::TakeInProcessBridge(host);
  ASSERT_FALSE(host->GetNSWindowMojo());

  // Without the fix, this dereferences the null mojo interface in the monitor's
  // remove closure.
  monitor.reset();

  // Restore the bridge so the host tears down normally.
  BridgedNativeWidgetTestApi::RestoreInProcessBridge(host, std::move(bridge));
  ASSERT_TRUE(host->GetNSWindowMojo());
  widget->CloseNow();
}

namespace {

class ThemeChangeCountingWidgetObserver : public WidgetObserver {
 public:
  explicit ThemeChangeCountingWidgetObserver(Widget* widget) {
    observation_.Observe(widget);
  }

  void OnWidgetThemeChanged(Widget* widget) override { ++theme_changed_count_; }
  void OnWidgetDestroying(Widget* widget) override { observation_.Reset(); }

  int theme_changed_count() const { return theme_changed_count_; }

 private:
  int theme_changed_count_ = 0;
  base::ScopedObservation<Widget, WidgetObserver> observation_{this};
};

class TestNativeThemeObserver : public ui::NativeThemeObserver {
 public:
  explicit TestNativeThemeObserver(ui::NativeTheme* theme) {
    observation_.Observe(theme);
  }

  void OnNativeThemeUpdated(ui::NativeTheme* theme) override {
    ++theme_updated_count_;
  }

  int theme_updated_count() const { return theme_updated_count_; }

 private:
  int theme_updated_count_ = 0;
  base::ScopedObservation<ui::NativeTheme, ui::NativeThemeObserver>
      observation_{this};
};

}  // namespace

// Tests that OnWindowNativeThemeChanged() on a window host only triggers
// theme change on the target widget and does not notify the global NativeTheme.
TEST_F(NativeWidgetMacTest, OnWindowNativeThemeChangedScopesToTargetWidget) {
  base::test::ScopedFeatureList feature_list(
      ::features::kThemeChangeOptimization);
  ui::MockOsSettingsProvider os_settings_provider;

  Widget* widget1 = CreateTopLevelPlatformWidget();
  widget1->Show();
  widget1->ThemeChanged();
  Widget* widget2 = CreateTopLevelPlatformWidget();
  widget2->Show();
  widget2->ThemeChanged();

  {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  ThemeChangeCountingWidgetObserver observer1(widget1);
  ThemeChangeCountingWidgetObserver observer2(widget2);
  TestNativeThemeObserver global_theme_observer(
      ui::NativeTheme::GetInstanceForNativeUi());

  BridgedNativeWidgetTestApi(widget1).OnSystemColorsChanged();
  {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Widget1 should have received a theme change, while Widget2 and process-wide
  // NativeTheme should NOT have received notifications.
  EXPECT_EQ(1, observer1.theme_changed_count());
  EXPECT_EQ(0, observer2.theme_changed_count());
  EXPECT_EQ(0, global_theme_observer.theme_updated_count());

  // Subsequent OnSystemColorsChanged() should also trigger a theme change on
  // widget1 even after last_color_provider_key_ is populated.
  BridgedNativeWidgetTestApi(widget1).OnSystemColorsChanged();
  {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  EXPECT_EQ(2, observer1.theme_changed_count());

  widget1->CloseNow();
  widget2->CloseNow();
}

TEST_F(NativeWidgetMacTest,
       SystemColorsNotificationUpdatesGlobalThemeWhenEnabled) {
  base::test::ScopedFeatureList feature_list(
      ::features::kThemeChangeOptimization);
  {
    ui::OsSettingsProviderMac os_settings_provider(
        ui::OsSettingsProvider::PriorityLevel::kTesting);

    auto* const native_theme = ui::NativeTheme::GetInstanceForNativeUi();
    TestNativeThemeObserver global_theme_observer(native_theme);
    const size_t initial_version = native_theme->system_color_version();

    [[NSNotificationCenter defaultCenter]
        postNotificationName:NSSystemColorsDidChangeNotification
                      object:nil];

    EXPECT_GT(global_theme_observer.theme_updated_count(), 0);
    EXPECT_GT(native_theme->system_color_version(), initial_version);
  }
  // Restore default test settings on NativeTheme for subsequent tests.
  ui::MockOsSettingsProvider reset_settings_provider;
}

TEST_F(NativeWidgetMacTest,
       OnWindowNativeThemeChangedNotifiesGlobalWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(::features::kThemeChangeOptimization);

  Widget* widget = CreateTopLevelPlatformWidget();
  widget->Show();

  TestNativeThemeObserver global_theme_observer(
      ui::NativeTheme::GetInstanceForNativeUi());

  BridgedNativeWidgetTestApi(widget).OnSystemColorsChanged();

  EXPECT_GT(global_theme_observer.theme_updated_count(), 0);

  widget->CloseNow();
}

// Verifies that when a window moves and resizes simultaneously, the size change
// is notified before the move change so that observers do not observe the new
// window bounds with an outdated root view size.
TEST_F(NativeWidgetMacTest, SizeChangeNotifiedBeforeMoveChange) {
  Widget* widget = CreateTopLevelPlatformWidget();
  widget->SetBounds(gfx::Rect(100, 100, 300, 300));
  widget->Show();

  class TestBoundsObserver : public WidgetObserver {
   public:
    void OnWidgetBoundsChanged(Widget* widget,
                               const gfx::Rect& new_bounds) override {
      EXPECT_EQ(widget->GetRootView()->size(),
                widget->GetClientAreaBoundsInScreen().size());
    }
  };

  TestBoundsObserver observer;
  widget->AddObserver(&observer);

  // Move and resize simultaneously.
  widget->SetBounds(gfx::Rect(200, 200, 400, 400));

  widget->RemoveObserver(&observer);
  widget->CloseNow();
}

namespace {

class TestImmersiveModeRevealClient : public ImmersiveModeRevealClient {
 public:
  void OnImmersiveModeToolbarRevealChanged(bool is_revealed) override {}
  void OnImmersiveModeMenuBarRevealChanged(double reveal_amount) override {}
  void OnAutohidingMenuBarHeightChanged(int menu_bar_height) override {}
  void OnImmersiveModeTitlebarFrameChanged(const gfx::Rect& frame) override {
    titlebar_frames.push_back(frame);
  }

  base::WeakPtr<TestImmersiveModeRevealClient> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  std::vector<gfx::Rect> titlebar_frames;

 private:
  base::WeakPtrFactory<TestImmersiveModeRevealClient> weak_ptr_factory_{this};
};

}  // namespace

// Immersive fullscreen v2: enabling it adds the transparent titlebar accessory,
// disabling it removes it, and titlebar frame changes reach the reveal client.
TEST_F(NativeWidgetMacTest, ImmersiveFullscreenWithTransparentTitlebar) {
  Widget* widget = CreateTopLevelPlatformWidget();
  widget->Show();
  NativeWidgetMacNSWindowHost* host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          widget->GetNativeWindow());
  remote_cocoa::NativeWidgetNSWindowBridge* bridge =
      host->GetInProcessNSWindowBridge();
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  const NSUInteger accessory_count =
      window.titlebarAccessoryViewControllers.count;

  bridge->EnableImmersiveFullscreenWithTransparentTitlebar();
  EXPECT_TRUE(bridge->ImmersiveFullscreenEnabled());
  EXPECT_EQ(accessory_count + 1, window.titlebarAccessoryViewControllers.count);

  TestImmersiveModeRevealClient reveal_client;
  host->set_immersive_mode_reveal_client(reveal_client.GetWeakPtr());
  const gfx::Rect frame(0, -32, 400, 32);
  bridge->OnImmersiveFullscreenTitlebarFrameChanged(frame);
  EXPECT_THAT(reveal_client.titlebar_frames, testing::ElementsAre(frame));

  bridge->DisableImmersiveFullscreen();
  EXPECT_FALSE(bridge->ImmersiveFullscreenEnabled());
  EXPECT_EQ(accessory_count, window.titlebarAccessoryViewControllers.count);

  widget->CloseNow();
}

// Verifies that UpdateImmersiveFullscreenTabWidget() detaches on 0, ignores
// unknown non-zero widget IDs without detaching an active tab widget, and
// attaches on valid widget IDs.
TEST_F(NativeWidgetMacTest,
       UpdateImmersiveFullscreenTabWidgetIgnoresUnknownId) {
  Widget::InitParams browser_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto browser_widget = std::make_unique<Widget>();
  browser_params.native_widget =
      new BrowserWindowNativeWidgetMac(browser_widget.get());
  browser_params.bounds = gfx::Rect(0, 0, 400, 300);
  browser_widget->Init(std::move(browser_params));
  browser_widget->Show();

  Widget::InitParams overlay_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  overlay_params.parent = browser_widget->GetNativeView();
  overlay_params.is_overlay = true;
  overlay_params.bounds = gfx::Rect(0, 0, 400, 100);
  auto overlay_widget = std::make_unique<Widget>();
  overlay_widget->Init(std::move(overlay_params));
  overlay_widget->Show();

  Widget::InitParams tab_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  tab_params.parent = overlay_widget->GetNativeView();
  tab_params.is_overlay = true;
  tab_params.bounds = gfx::Rect(0, 0, 400, 40);
  auto tab_widget = std::make_unique<Widget>();
  tab_widget->Init(std::move(tab_params));
  tab_widget->Show();

  NativeWidgetMacNSWindowHost* browser_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          browser_widget->GetNativeWindow());
  NativeWidgetMacNSWindowHost* overlay_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          overlay_widget->GetNativeWindow());
  NativeWidgetMacNSWindowHost* tab_host =
      NativeWidgetMacNSWindowHost::GetFromNativeWindow(
          tab_widget->GetNativeWindow());
  remote_cocoa::NativeWidgetNSWindowBridge* bridge =
      browser_host->GetInProcessNSWindowBridge();
  const uint64_t overlay_id = overlay_host->bridged_native_widget_id();
  const uint64_t tab_id = tab_host->bridged_native_widget_id();
  uint64_t unknown_id = tab_id + 1;
  while (remote_cocoa::NativeWidgetNSWindowBridge::GetFromId(unknown_id)) {
    ++unknown_id;
  }
  base::ScopedClosureRunner disable_immersive(base::BindOnce(
      &remote_cocoa::NativeWidgetNSWindowBridge::DisableImmersiveFullscreen,
      bridge->GetWeakPtr()));
  bridge->EnableImmersiveFullscreen(overlay_id, tab_id);
  ASSERT_TRUE(bridge->ShouldUseCustomTitlebarHeightForFullscreen());

  bridge->UpdateImmersiveFullscreenTabWidget(unknown_id);

  EXPECT_TRUE(bridge->ShouldUseCustomTitlebarHeightForFullscreen());

  bridge->UpdateImmersiveFullscreenTabWidget(0);

  EXPECT_FALSE(bridge->ShouldUseCustomTitlebarHeightForFullscreen());

  bridge->UpdateImmersiveFullscreenTabWidget(unknown_id);

  EXPECT_FALSE(bridge->ShouldUseCustomTitlebarHeightForFullscreen());

  bridge->UpdateImmersiveFullscreenTabWidget(tab_id);

  EXPECT_TRUE(bridge->ShouldUseCustomTitlebarHeightForFullscreen());
}

TEST_F(NativeWidgetMacTest, SetAspectRatioResetsWhenEmpty) {
  Widget* widget = CreateTopLevelPlatformWidget();
  widget->SetBounds(gfx::Rect(100, 100, 400, 200));
  widget->Show();
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  id<NSWindowDelegate> delegate = [window delegate];
  ASSERT_TRUE(delegate);

  constexpr gfx::SizeF kAspectRatio(2.0f, 1.0f);
  const NSSize target_size = NSMakeSize(400, 400);

  // Initially resizing is unconstrained.
  EXPECT_TRUE(NSEqualSizes(
      [delegate windowWillResize:window toSize:target_size], target_size));

  // Setting a 2:1 aspect ratio constrains resizing.
  widget->SetAspectRatio(kAspectRatio);
  const NSSize constrained_size = [delegate windowWillResize:window
                                                      toSize:target_size];
  ASSERT_FALSE(NSEqualSizes(constrained_size, target_size));

  // Non-finite ratios are ignored without modifying or clearing the active
  // aspect ratio, both via Widget and directly on NativeWidgetMac. Construct a
  // NaN component via InvScale because gfx::SizeF's constructor clamps NaN to
  // 0 (empty).
  gfx::SizeF nan_size(1.0f, 1.0f);
  nan_size.InvScale(std::numeric_limits<float>::quiet_NaN());
  for (const gfx::SizeF& invalid_size : {
           gfx::SizeF(std::numeric_limits<float>::infinity(), 1.0f),
           gfx::SizeF(1.0f, std::numeric_limits<float>::infinity()),
           gfx::SizeF(std::numeric_limits<float>::infinity(),
                      std::numeric_limits<float>::infinity()),
           nan_size,
       }) {
    widget->SetAspectRatio(invalid_size);
    EXPECT_TRUE(NSEqualSizes([delegate windowWillResize:window
                                                 toSize:target_size],
                             constrained_size));
    widget->native_widget_private()->SetAspectRatio(invalid_size, gfx::Size());
    EXPECT_TRUE(NSEqualSizes([delegate windowWillResize:window
                                                 toSize:target_size],
                             constrained_size));
  }

  // Passing an empty aspect ratio resets the constraint so resizing is no
  // longer constrained.
  for (const gfx::SizeF& empty_size :
       {gfx::SizeF(), gfx::SizeF(0.0f, 100.0f), gfx::SizeF(100.0f, 0.0f)}) {
    widget->SetAspectRatio(kAspectRatio);
    ASSERT_TRUE(NSEqualSizes([delegate windowWillResize:window
                                                 toSize:target_size],
                             constrained_size));

    widget->SetAspectRatio(empty_size);
    EXPECT_TRUE(NSEqualSizes(
        [delegate windowWillResize:window toSize:target_size], target_size));
  }

  widget->CloseNow();
}

}  // namespace views::test

@implementation TestStopAnimationWaiter
- (void)setWindowStateForEnd {
  views::test::ScopedSwizzleWaiter::OriginalSetWindowStateForEnd(self, _cmd);
}
@end

@implementation TestStalledAnimation
- (void)startAnimation {
}
@end

@implementation NativeWidgetMacTestWindow

@synthesize invalidateShadowCount = _invalidateShadowCount;
@synthesize setStyleMaskCount = _setStyleMaskCount;
@synthesize fakeOnInactiveSpace = _fakeOnInactiveSpace;
@synthesize fakeOcclusionStateVisible = _fakeOcclusionStateVisible;
@synthesize fakeAncestorsUpdateCursorWhileKey =
    _fakeAncestorsUpdateCursorWhileKey;
@synthesize deallocFlag = _deallocFlag;

- (void)dealloc {
  if (_deallocFlag) {
    DCHECK(!*_deallocFlag);
    *_deallocFlag = true;
  }
}

- (void)invalidateShadow {
  ++_invalidateShadowCount;
  [super invalidateShadow];
}

- (void)setStyleMask:(NSWindowStyleMask)styleMask {
  ++_setStyleMaskCount;
  [super setStyleMask:styleMask];
}

- (BOOL)isOnActiveSpace {
  return !_fakeOnInactiveSpace;
}

- (BOOL)ancestorsUpdateCursorWhileKey {
  return _fakeAncestorsUpdateCursorWhileKey;
}

- (NSWindowOcclusionState)occlusionState {
  if (_fakeOcclusionStateVisible) {
    return [super occlusionState] | NSWindowOcclusionStateVisible;
  }
  if (_fakeOnInactiveSpace) {
    return [super occlusionState] & ~NSWindowOcclusionStateVisible;
  }
  return [super occlusionState];
}

@end

@implementation MockBridgedView

@synthesize drawRectCount = _drawRectCount;
@synthesize lastDirtyRect = _lastDirtyRect;

- (void)drawRect:(NSRect)dirtyRect {
  ++_drawRectCount;
  _lastDirtyRect = dirtyRect;
}

@end

@implementation FocusableTestNSView
- (BOOL)acceptsFirstResponder {
  return YES;
}
@end
