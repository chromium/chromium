// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "build/build_config.h"
#include "ui/aura/env.h"
#include "ui/aura/native_window_occlusion_tracker.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/hit_test.h"
#include "ui/base/ui_base_types.h"
#include "ui/compositor/compositor.h"
#include "ui/display/display_switches.h"
#include "ui/events/base_event_utils.h"
#include "ui/platform_window/platform_window.h"
#include "ui/views/test/configurable_test_custom_frame_view.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_platform.h"
#include "ui/views/widget/widget_delegate.h"

#if BUILDFLAG(IS_LINUX)
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "ui/aura/scoped_enable_unadjusted_mouse_events.h"
#include "ui/aura/window_targeter.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/platform_window/extensions/system_modal_extension.h"
#include "ui/platform_window/extensions/wayland_extension.h"
#include "ui/platform_window/stub/stub_window.h"
#include "ui/platform_window/wm/wm_move_loop_handler.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_linux.h"
#include "ui/views/widget/native_widget_aura.h"
#include "ui/views/widget/widget_observer.h"
#endif

namespace views {

// This tests the wayland and linux(x11) implementation of the
// DesktopWindowTreeHostPlatform.

namespace {

class MouseEventRecorder : public ui::EventHandler {
 public:
  MouseEventRecorder() = default;

  MouseEventRecorder(const MouseEventRecorder&) = delete;
  MouseEventRecorder& operator=(const MouseEventRecorder&) = delete;

  ~MouseEventRecorder() override = default;

  void Reset() { mouse_events_.clear(); }

  const std::vector<ui::MouseEvent>& mouse_events() const {
    return mouse_events_;
  }

 private:
  // ui::EventHandler:
  void OnMouseEvent(ui::MouseEvent* mouse) override {
    mouse_events_.push_back(*mouse);
  }

  std::vector<ui::MouseEvent> mouse_events_;
};

#if BUILDFLAG(IS_LINUX)
class TouchEventTypeRecorder : public ui::EventHandler {
 public:
  TouchEventTypeRecorder() = default;
  TouchEventTypeRecorder(const TouchEventTypeRecorder&) = delete;
  TouchEventTypeRecorder& operator=(const TouchEventTypeRecorder&) = delete;
  ~TouchEventTypeRecorder() override = default;

  void Reset() { event_types_.clear(); }

  const std::vector<ui::EventType>& event_types() const { return event_types_; }

 private:
  // ui::EventHandler:
  void OnTouchEvent(ui::TouchEvent* touch) override {
    event_types_.push_back(touch->type());
  }

  std::vector<ui::EventType> event_types_;
};
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace

class ShapedWidgetDelegate : public WidgetDelegateView {
 public:
  ShapedWidgetDelegate() = default;

  ShapedWidgetDelegate(const ShapedWidgetDelegate&) = delete;
  ShapedWidgetDelegate& operator=(const ShapedWidgetDelegate&) = delete;

  ~ShapedWidgetDelegate() override = default;

  // WidgetDelegateView:
  std::unique_ptr<FrameView> CreateFrameView(Widget* widget) override {
    // Create a FrameView with a window mask with the bottom right
    // corner cut out.
    auto frame_view = std::make_unique<test::ConfigurableTestCustomFrameView>();
    frame_view->SetWindowMaskCallback(
        base::BindRepeating([](const gfx::Size& size, SkPath* window_mask) {
          int right = size.width();
          int bottom = size.height();

          *window_mask = SkPath::Polygon(
              {
                  SkPoint(0, 0),
                  SkPoint(0, bottom),
                  SkPoint(right, bottom),
                  SkPoint(right, 10),
                  SkPoint(right - 10, 10),
                  SkPoint(right - 10, 0),
              },
              /*isClosed=*/true);
        }));

    frame_view->SetHitTestCallback(
        base::BindRepeating([](const gfx::Point& point) -> int {
          if (point == gfx::Point(500, 500)) {
            return HTBOTTOM;
          }

          return HTNOWHERE;
        }));

    return std::move(frame_view);
  }
};

class DesktopWindowTreeHostPlatformImplTest : public ViewsTestBase {
 public:
  DesktopWindowTreeHostPlatformImplTest() = default;
  DesktopWindowTreeHostPlatformImplTest(
      const DesktopWindowTreeHostPlatformImplTest&) = delete;
  DesktopWindowTreeHostPlatformImplTest& operator=(
      const DesktopWindowTreeHostPlatformImplTest&) = delete;
  ~DesktopWindowTreeHostPlatformImplTest() override = default;

  void SetUp() override {
    set_native_widget_type(NativeWidgetType::kDesktop);

    ViewsTestBase::SetUp();
  }

 protected:
  // Creates a widget of size 100x100.
  std::unique_ptr<Widget> CreateWidget(WidgetDelegate* delegate) {
    auto widget = std::make_unique<Widget>();
    Widget::InitParams params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                              Widget::InitParams::TYPE_WINDOW);
    params.delegate = delegate;
    params.remove_standard_frame = true;
    params.bounds = gfx::Rect(100, 100, 100, 100);
    widget->Init(std::move(params));
    return widget;
  }
};

TEST_F(DesktopWindowTreeHostPlatformImplTest,
       ChildWindowDestructionDuringTearDown) {
  Widget parent_widget;
  Widget::InitParams parent_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  parent_widget.Init(std::move(parent_params));
  parent_widget.Show();

  Widget child_widget;
  Widget::InitParams child_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  child_params.parent = parent_widget.GetNativeWindow();
  child_widget.Init(std::move(child_params));
  child_widget.Show();

  // Sanity check that the two widgets each have their own XID.
  ASSERT_NE(parent_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget(),
            child_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget());
  Widget::CloseAllWidgets();
  EXPECT_TRUE(DesktopWindowTreeHostPlatform::GetAllOpenWindows().empty());
}

TEST_F(DesktopWindowTreeHostPlatformImplTest, MouseNCEvents) {
  std::unique_ptr<Widget> widget = CreateWidget(new ShapedWidgetDelegate());
  widget->Show();

  base::RunLoop().RunUntilIdle();

  widget->SetBounds(gfx::Rect(100, 100, 501, 501));

  base::RunLoop().RunUntilIdle();

  MouseEventRecorder recorder;
  widget->GetNativeWindow()->AddPreTargetHandler(&recorder);

  auto* host_platform = static_cast<DesktopWindowTreeHostPlatform*>(
      widget->GetNativeWindow()->GetHost());
  ASSERT_TRUE(host_platform);

  ui::MouseEvent event(ui::EventType::kMousePressed, gfx::PointF(500, 500),
                       gfx::PointF(500, 500), base::TimeTicks::Now(), 0, 0, {});
  host_platform->DispatchEvent(&event);

  ASSERT_EQ(1u, recorder.mouse_events().size());
  EXPECT_EQ(ui::EventType::kMousePressed, recorder.mouse_events()[0].type());
  EXPECT_TRUE(recorder.mouse_events()[0].flags() & ui::EF_IS_NON_CLIENT);

  widget->GetNativeWindow()->RemovePreTargetHandler(&recorder);
}

// Checks that the visibility of the content window of
// `DesktopWindowTreeHostPlatform` matches the visibility of the ui compositor.
TEST_F(DesktopWindowTreeHostPlatformImplTest,
       ContentWindowVisibilityMatchesCompositorVisibility) {
  std::unique_ptr<Widget> widget = CreateWidget(new ShapedWidgetDelegate());
  // Disable native occlusion tracking so it doesn't interfere with visibility
  // for this test.
  aura::NativeWindowOcclusionTracker::DisableNativeWindowOcclusionTracking(
      widget->GetNativeWindow()->GetHost());
  widget->Show();
  base::RunLoop().RunUntilIdle();

  auto* host_platform = static_cast<DesktopWindowTreeHostPlatform*>(
      widget->GetNativeWindow()->GetHost());
  ASSERT_TRUE(host_platform);
  auto* compositor = host_platform->compositor();
  ASSERT_TRUE(compositor);

  EXPECT_TRUE(compositor->IsVisible());
  EXPECT_TRUE(host_platform->GetContentWindow()->IsVisible());

  // Mark as not visible via `WindowTreeHost`.
  host_platform->Hide();
  EXPECT_FALSE(compositor->IsVisible());
  EXPECT_FALSE(host_platform->GetContentWindow()->IsVisible());

  // Mark as visible via `WindowTreeHost`.
  static_cast<aura::WindowTreeHost*>(host_platform)->Show();
  EXPECT_TRUE(compositor->IsVisible());
  EXPECT_TRUE(host_platform->GetContentWindow()->IsVisible());

  // Mark compositor directly as not visible.
  compositor->SetVisible(false);
  EXPECT_FALSE(compositor->IsVisible());
  EXPECT_FALSE(host_platform->GetContentWindow()->IsVisible());

  // Mark compositor directly as visible.
  compositor->SetVisible(true);
  EXPECT_TRUE(compositor->IsVisible());
  EXPECT_TRUE(host_platform->GetContentWindow()->IsVisible());
}

// Checks that a call to `SetZOrderLevel` on a `PlatformWindow` sets the z order
// on the associated `Widget`.
TEST_F(DesktopWindowTreeHostPlatformImplTest,
       SetZOrderCorrectlySetsZOrderOnPlatformWindows) {
  // We want the widget to be initialized with a non-default z order to check
  // that it gets initialized with the correct z order.
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.z_order = ui::ZOrderLevel::kFloatingWindow;
  widget.Init(std::move(params));
  widget.Show();

  auto* host_platform = static_cast<DesktopWindowTreeHostPlatform*>(
      widget.GetNativeWindow()->GetHost());
  ASSERT_TRUE(host_platform);

  auto* platform_window = host_platform->platform_window();
  ASSERT_EQ(ui::ZOrderLevel::kFloatingWindow,
            platform_window->GetZOrderLevel());
  ASSERT_EQ(ui::ZOrderLevel::kFloatingWindow, widget.GetZOrderLevel());

  platform_window->SetZOrderLevel(ui::ZOrderLevel::kNormal);
  EXPECT_EQ(ui::ZOrderLevel::kNormal, platform_window->GetZOrderLevel());
  EXPECT_EQ(ui::ZOrderLevel::kNormal, widget.GetZOrderLevel());
}

class DesktopWindowTreeHostPlatformImplHighDPITest
    : public DesktopWindowTreeHostPlatformImplTest {
 public:
  DesktopWindowTreeHostPlatformImplHighDPITest() = default;
  ~DesktopWindowTreeHostPlatformImplHighDPITest() override = default;

 private:
  void SetUp() override {
    base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "2");

    DesktopWindowTreeHostPlatformImplTest::SetUp();
  }
};

TEST_F(DesktopWindowTreeHostPlatformImplHighDPITest, MouseNCEvents) {
  std::unique_ptr<Widget> widget = CreateWidget(new ShapedWidgetDelegate());
  widget->Show();

  widget->SetBounds(gfx::Rect(100, 100, 1000, 1000));
  base::RunLoop().RunUntilIdle();

  MouseEventRecorder recorder;
  widget->GetNativeWindow()->AddPreTargetHandler(&recorder);

  auto* host_platform = static_cast<DesktopWindowTreeHostPlatform*>(
      widget->GetNativeWindow()->GetHost());
  ASSERT_TRUE(host_platform);

  ui::MouseEvent event(ui::EventType::kMousePressed, gfx::PointF(1001, 1001),
                       gfx::PointF(1001, 1001), base::TimeTicks::Now(), 0, 0,
                       {});
  host_platform->DispatchEvent(&event);

  EXPECT_EQ(1u, recorder.mouse_events().size());
  EXPECT_EQ(gfx::Point(500, 500), recorder.mouse_events()[0].location());
  EXPECT_EQ(ui::EventType::kMousePressed, recorder.mouse_events()[0].type());
  EXPECT_TRUE(recorder.mouse_events()[0].flags() & ui::EF_IS_NON_CLIENT);

  widget->GetNativeWindow()->RemovePreTargetHandler(&recorder);
}

class DesktopWindowTreeHostPlatformImplFractionalScaleTest
    : public DesktopWindowTreeHostPlatformImplTest,
      public testing::WithParamInterface<const char*> {
 private:
  void SetUp() override {
    base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
        switches::kForceDeviceScaleFactor, GetParam());
    DesktopWindowTreeHostPlatformImplTest::SetUp();
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         DesktopWindowTreeHostPlatformImplFractionalScaleTest,
                         testing::Values("1.296875", "2.333"));

// Creating a window with the restored bounds of a previous one must not make it
// grow (https://crbug.com/40239442).
TEST_P(DesktopWindowTreeHostPlatformImplFractionalScaleTest,
       RestoredBoundsRoundTrip) {
  constexpr gfx::Rect kBounds(51, 49, 201, 151);
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = kBounds;
  widget.Init(std::move(params));
  EXPECT_EQ(kBounds, widget.GetRestoredBounds());

  widget.Maximize();
  EXPECT_EQ(kBounds, widget.GetRestoredBounds());
}

// Bounds set by the window manager may not convert to DIPs exactly.
TEST_P(DesktopWindowTreeHostPlatformImplFractionalScaleTest,
       EnclosedDIPDoesNotExceedPixels) {
  std::unique_ptr<Widget> widget = CreateWidget(new ShapedWidgetDelegate());
  const auto* host = DesktopWindowTreeHostPlatform::GetHostForWidget(
      widget->GetNativeWindow()->GetHost()->GetAcceleratedWidget());
  ASSERT_TRUE(host);
  for (int i = 0; i < 1000; ++i) {
    const gfx::Rect pixels(-i, i, 1000 + 2 * i, 700);
    const gfx::Rect dip = host->ConvertRectToEnclosedDIP(pixels);
    const gfx::Rect round_trip = host->ConvertRectToPixels(dip);
    EXPECT_TRUE(pixels.Contains(round_trip))
        << pixels.ToString() << " became " << round_trip.ToString();
    EXPECT_EQ(dip, host->ConvertRectToEnclosedDIP(round_trip));
  }
}

#if BUILDFLAG(IS_LINUX)
// Verifies that disabling event listening (e.g. for a modal dialog) cancels
// active touches and clears held mouse button and drag-press state even if no
// release event reaches the host window, and that normal touch and mouse input
// resumes once event listening is re-enabled.
TEST_F(DesktopWindowTreeHostPlatformImplTest,
       DisableEventListeningClearsInputState) {
  auto widget = std::make_unique<Widget>();
  Widget::InitParams params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                            Widget::InitParams::TYPE_WINDOW);
  auto* native_widget = new DesktopNativeWidgetAura(widget.get());
  params.native_widget = native_widget;
  auto* host_linux =
      new DesktopWindowTreeHostLinux(widget.get(), native_widget);
  params.desktop_window_tree_host = host_linux;
  params.remove_standard_frame = true;
  params.bounds = gfx::Rect(100, 100, 100, 100);
  widget->Init(std::move(params));
  widget->Show();

  aura::Window* content_window = widget->GetNativeWindow();
  ASSERT_TRUE(content_window);
  ui::PlatformWindowDelegate* platform_delegate = host_linux;
  aura::WindowEventDispatcher* dispatcher =
      host_linux->AsWindowTreeHost()->dispatcher();

  TouchEventTypeRecorder touch_recorder;
  content_window->AddPreTargetHandler(&touch_recorder);

  auto* env = aura::Env::GetInstance();
  base::TimeTicks time = ui::EventTimeForNow();
  auto dispatch_touch = [&](ui::EventType type, const gfx::Point& location) {
    time += base::Milliseconds(10);
    ui::TouchEvent event(
        type, location, time,
        ui::PointerDetails(ui::EventPointerType::kTouch, /*pointer_id=*/0));
    platform_delegate->DispatchEvent(&event);
  };

  // Press a touch on the window, then disable event listening without
  // delivering a touch release (simulating a modal dialog consuming the
  // release).
  constexpr gfx::Point kPoint(50, 50);
  dispatch_touch(ui::EventType::kTouchPressed, kPoint);
  ASSERT_TRUE(env->is_touch_down());
  ASSERT_EQ(std::vector<ui::EventType>({ui::EventType::kTouchPressed}),
            touch_recorder.event_types());

  base::OnceClosure enable_events = host_linux->DisableEventListening();
  EXPECT_EQ(std::vector<ui::EventType>(
                {ui::EventType::kTouchPressed, ui::EventType::kTouchCancelled}),
            touch_recorder.event_types());
  EXPECT_FALSE(env->is_touch_down());
  EXPECT_FALSE(env->ConsumeTouchForDrag(content_window));

  std::move(enable_events).Run();
  EXPECT_FALSE(env->is_touch_down());
  EXPECT_FALSE(env->ConsumeTouchForDrag(content_window));

  // Likewise, a left mouse press held when event listening is disabled is
  // cleared even when the release is consumed outside the host window.
  time += base::Milliseconds(10);
  ui::MouseEvent mouse_press(ui::EventType::kMousePressed, kPoint, kPoint, time,
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  platform_delegate->DispatchEvent(&mouse_press);
  ASSERT_TRUE(env->IsLeftMouseButtonDown());
  ASSERT_EQ(content_window, dispatcher->mouse_pressed_handler());

  enable_events = host_linux->DisableEventListening();
  EXPECT_FALSE(env->IsLeftMouseButtonDown());
  EXPECT_FALSE(env->ConsumeLeftMousePressForDrag(content_window));
  EXPECT_EQ(nullptr, dispatcher->mouse_pressed_handler());

  std::move(enable_events).Run();
  EXPECT_FALSE(env->IsLeftMouseButtonDown());
  EXPECT_FALSE(env->ConsumeLeftMousePressForDrag(content_window));
  // Verify the recorded press target itself was cleared, not only the button
  // flags.
  env->set_mouse_button_flags(ui::EF_LEFT_MOUSE_BUTTON);
  EXPECT_FALSE(env->ConsumeLeftMousePressForDrag(content_window));
  env->set_mouse_button_flags(ui::EF_NONE);

  // Once event listening is re-enabled, new touch and mouse presses are
  // dispatched and tracked normally.
  touch_recorder.Reset();
  constexpr gfx::Point kNextPoint(60, 60);
  dispatch_touch(ui::EventType::kTouchPressed, kNextPoint);
  EXPECT_EQ(std::vector<ui::EventType>({ui::EventType::kTouchPressed}),
            touch_recorder.event_types());
  EXPECT_TRUE(env->is_touch_down());
  EXPECT_EQ(content_window->GetBoundsInScreen().origin() +
                kNextPoint.OffsetFromOrigin(),
            env->ConsumeTouchForDrag(content_window));
  dispatch_touch(ui::EventType::kTouchReleased, kNextPoint);
  EXPECT_FALSE(env->is_touch_down());

  time += base::Milliseconds(10);
  ui::MouseEvent next_mouse_press(ui::EventType::kMousePressed, kNextPoint,
                                  kNextPoint, time, ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON);
  platform_delegate->DispatchEvent(&next_mouse_press);
  EXPECT_TRUE(env->ConsumeLeftMousePressForDrag(content_window));
  time += base::Milliseconds(10);
  ui::MouseEvent next_mouse_release(ui::EventType::kMouseReleased, kNextPoint,
                                    kNextPoint, time, ui::EF_LEFT_MOUSE_BUTTON,
                                    ui::EF_LEFT_MOUSE_BUTTON);
  platform_delegate->DispatchEvent(&next_mouse_release);

  content_window->RemovePreTargetHandler(&touch_recorder);

  // Closing the widget synchronously during touch cancellation inside
  // DisableEventListening() must be handled safely.
  class CloseOnTouchCancelHandler : public ui::EventHandler {
   public:
    explicit CloseOnTouchCancelHandler(Widget* widget) : widget_(widget) {}
    void OnTouchEvent(ui::TouchEvent* touch) override {
      if (touch->type() == ui::EventType::kTouchCancelled) {
        widget_->GetNativeWindow()->RemovePreTargetHandler(this);
        widget_->CloseNow();
      }
    }

   private:
    raw_ptr<Widget> widget_;
  } close_handler(widget.get());

  content_window->AddPreTargetHandler(&close_handler);
  dispatch_touch(ui::EventType::kTouchPressed, kPoint);
  enable_events = host_linux->DisableEventListening();
  std::move(enable_events).Run();
  if (widget->GetNativeWindow()) {
    widget->GetNativeWindow()->RemovePreTargetHandler(&close_handler);
  }
}

namespace {

// Replaces the platform window's move loop handler and runs `on_run_` instead
// of a real move loop.
class FakeWmMoveLoopHandler : public ui::WmMoveLoopHandler {
 public:
  explicit FakeWmMoveLoopHandler(ui::PlatformWindow* window)
      : window_(window), original_(ui::GetWmMoveLoopHandler(*window)) {
    ui::SetWmMoveLoopHandler(window_, this);
  }
  FakeWmMoveLoopHandler(const FakeWmMoveLoopHandler&) = delete;
  FakeWmMoveLoopHandler& operator=(const FakeWmMoveLoopHandler&) = delete;
  ~FakeWmMoveLoopHandler() override {
    ui::SetWmMoveLoopHandler(window_, original_);
  }

  void set_on_run(base::OnceCallback<bool()> on_run) {
    on_run_ = std::move(on_run);
  }

  // ui::WmMoveLoopHandler:
  bool RunMoveLoop(const gfx::Vector2d& drag_offset) override {
    return std::move(on_run_).Run();
  }
  void EndMoveLoop() override {}

 private:
  raw_ptr<ui::PlatformWindow> window_;
  raw_ptr<ui::WmMoveLoopHandler> original_;
  base::OnceCallback<bool()> on_run_;
};

}  // namespace

// Verifies that a move loop clears the held mouse button state when the
// platform consumes the release that ends it, unless capture was transferred
// to another window during the loop (e.g. a tab drag attaching to another tab
// strip with the button still held).
TEST_F(DesktopWindowTreeHostPlatformImplTest,
       RunMoveLoopClearsMouseButtonState) {
  std::unique_ptr<Widget> widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> target_widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->Show();
  target_widget->Show();
  auto* host = static_cast<DesktopWindowTreeHostPlatform*>(
      widget->GetNativeWindow()->GetHost());
  FakeWmMoveLoopHandler move_loop_handler(host->platform_window());
  auto* env = aura::Env::GetInstance();

  auto run_move_loop = [&]() {
    return widget->RunMoveLoop(gfx::Vector2d(), Widget::MoveLoopSource::kMouse,
                               Widget::MoveLoopEscapeBehavior::kDontHide);
  };

  for (bool moved : {true, false}) {
    // The loop ends without the release reaching aura.
    env->set_mouse_button_flags(ui::EF_LEFT_MOUSE_BUTTON);
    move_loop_handler.set_on_run(base::BindLambdaForTesting([&, moved]() {
      EXPECT_TRUE(env->IsLeftMouseButtonDown());
      EXPECT_TRUE(widget->GetNativeWindow()->HasCapture());
      return moved;
    }));
    EXPECT_EQ(moved ? Widget::MoveLoopResult::kSuccessful
                    : Widget::MoveLoopResult::kCanceled,
              run_move_loop());
    EXPECT_FALSE(env->IsMouseButtonDown());
    EXPECT_FALSE(widget->GetNativeWindow()->HasCapture());

    // Capture moves to another window while the loop runs.
    env->set_mouse_button_flags(ui::EF_LEFT_MOUSE_BUTTON);
    move_loop_handler.set_on_run(base::BindLambdaForTesting([&, moved]() {
      base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindLambdaForTesting([&]() {
            target_widget->GetNativeWindow()->SetCapture();
            run_loop.Quit();
          }));
      run_loop.Run();
      return moved;
    }));
    run_move_loop();
    EXPECT_TRUE(env->IsLeftMouseButtonDown());
    EXPECT_TRUE(target_widget->GetNativeWindow()->HasCapture());
    target_widget->GetNativeWindow()->ReleaseCapture();
  }

  env->set_mouse_button_flags(ui::EF_NONE);
}

TEST_F(DesktopWindowTreeHostPlatformImplTest,
       ActivateWithinToplevelOnInactiveHostAuraActivation) {
  class TestWaylandStubWindow : public ui::StubWindow,
                                public ui::WaylandExtension {
   public:
    TestWaylandStubWindow(ui::PlatformWindowDelegate* delegate,
                          gfx::AcceleratedWidget widget)
        : ui::StubWindow(gfx::Rect(100, 100, 100, 100)) {
      SetWaylandExtension(this, this);
      InitDelegateWithWidget(delegate, widget);
    }

    int platform_activate_count() const { return platform_activate_count_; }
    int within_toplevel_count() const { return within_toplevel_count_; }
    void set_on_within_toplevel(base::RepeatingClosure cb) {
      on_within_toplevel_ = std::move(cb);
    }

    // ui::StubWindow:
    void Activate() override {
      ++platform_activate_count_;
      delegate()->OnActivationChanged(true);
    }
    void Deactivate() override { delegate()->OnActivationChanged(false); }

    // ui::WaylandExtension:
    void RoundTripQueue() override {}
    bool HasInFlightRequestsForState() const override { return false; }
    int64_t GetVizSequenceIdForAppliedState() const override { return -1; }
    int64_t GetVizSequenceIdForLatchedState() const override { return -1; }
    void SetLatchImmediately(bool) override {}
    void ActivateWithinToplevel() override {
      ++within_toplevel_count_;
      if (on_within_toplevel_) {
        on_within_toplevel_.Run();
      }
    }

    base::WeakPtr<TestWaylandStubWindow> AsWeakPtr() {
      return weak_factory_.GetWeakPtr();
    }

   private:
    int platform_activate_count_ = 0;
    int within_toplevel_count_ = 0;
    base::RepeatingClosure on_within_toplevel_;
    base::WeakPtrFactory<TestWaylandStubWindow> weak_factory_{this};
  };

  class ScopedFactory : public aura::WindowTreeHostPlatform::
                            PlatformWindowFactoryDelegateForTesting {
   public:
    ScopedFactory() {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          this);
    }
    ~ScopedFactory() override {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          nullptr);
    }
    std::unique_ptr<ui::PlatformWindow> Create(
        aura::WindowTreeHostPlatform* host) override {
      auto stub = std::make_unique<TestWaylandStubWindow>(host, ++next_widget_);
      last_stub_ = stub->AsWeakPtr();
      return stub;
    }
    TestWaylandStubWindow* last_stub() const { return last_stub_.get(); }

   private:
    gfx::AcceleratedWidget next_widget_ = gfx::kNullAcceleratedWidget;
    base::WeakPtr<TestWaylandStubWindow> last_stub_;
  } factory;

  base::test::ScopedFeatureList enable_bubbles{
      features::kOzoneBubblesUsePlatformWidgets};

  auto parent_widget = std::make_unique<Widget>();
  Widget::InitParams parent_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto* native_widget = new DesktopNativeWidgetAura(parent_widget.get());
  parent_params.native_widget = native_widget;
  auto* parent_host =
      new DesktopWindowTreeHostLinux(parent_widget.get(), native_widget);
  parent_params.desktop_window_tree_host = parent_host;
  parent_params.remove_standard_frame = true;
  parent_params.bounds = gfx::Rect(100, 100, 100, 100);
  parent_widget->Init(std::move(parent_params));
  TestWaylandStubWindow* parent_stub = factory.last_stub();

  bool was_widget_active_on_press = false;
  class ActiveOnPressView : public View {
   public:
    explicit ActiveOnPressView(bool* flag) : flag_(flag) {}
    bool OnMousePressed(const ui::MouseEvent&) override {
      *flag_ = GetWidget()->IsActive();
      return true;
    }

   private:
    raw_ptr<bool> flag_;
  };
  auto* press_view =
      parent_widget->GetContentsView()->AddChildView(std::unique_ptr<View>(
          std::make_unique<ActiveOnPressView>(&was_widget_active_on_press)));
  press_view->SetBounds(0, 0, 100, 100);
  parent_widget->Show();
  ASSERT_TRUE(parent_host->IsActive());
  const int initial_platform_activates = parent_stub->platform_activate_count();

  parent_host->Deactivate();
  ASSERT_FALSE(parent_host->IsActive());
  parent_stub->set_on_within_toplevel(base::BindRepeating(
      [](DesktopWindowTreeHostLinux* host) {
        static_cast<ui::PlatformWindowDelegate*>(host)->OnActivationChanged(
            true);
      },
      parent_host));

  auto dispatch_click = [](DesktopWindowTreeHostLinux* host, int offset) {
    ui::MouseEvent press(ui::EventType::kMousePressed,
                         gfx::Point(offset, offset), gfx::Point(offset, offset),
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    static_cast<ui::PlatformWindowDelegate*>(host)->DispatchEvent(&press);
    ui::MouseEvent release(ui::EventType::kMouseReleased,
                           gfx::Point(offset, offset),
                           gfx::Point(offset, offset), ui::EventTimeForNow(),
                           ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    static_cast<ui::PlatformWindowDelegate*>(host)->DispatchEvent(&release);
  };
  dispatch_click(parent_host, 10);
  EXPECT_EQ(1, parent_stub->within_toplevel_count());
  EXPECT_EQ(initial_platform_activates, parent_stub->platform_activate_count());
  EXPECT_TRUE(was_widget_active_on_press);
  EXPECT_TRUE(parent_widget->IsActive());

  dispatch_click(parent_host, 15);
  EXPECT_EQ(1, parent_stub->within_toplevel_count());

  Widget bubble_widget;
  Widget::InitParams bubble_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_BUBBLE);
  bubble_params.parent = parent_widget->GetNativeWindow();
  bubble_params.bounds = gfx::Rect(110, 110, 50, 50);
  bubble_widget.Init(std::move(bubble_params));
  bubble_widget.Show();
  parent_host->Deactivate();
  parent_stub->set_on_within_toplevel(base::BindRepeating(
      [](DesktopWindowTreeHostLinux* host, Widget* bubble) {
        bubble->CloseNow();
        static_cast<ui::PlatformWindowDelegate*>(host)->OnActivationChanged(
            true);
      },
      parent_host, &bubble_widget));

  class ActivationRecorder : public WidgetObserver {
   public:
    explicit ActivationRecorder(Widget* widget) { obs_.Observe(widget); }
    void OnWidgetActivationChanged(Widget*, bool active) override {
      changes_.push_back(active);
    }
    const std::vector<bool>& changes() const { return changes_; }

   private:
    std::vector<bool> changes_;
    base::ScopedObservation<Widget, WidgetObserver> obs_{this};
  } recorder(parent_widget.get());

  Widget aura_child;
  Widget::InitParams child_params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW);
  child_params.bounds = gfx::Rect(10, 10, 40, 40);
  child_params.parent = parent_widget->GetNativeWindow();
  child_params.native_widget = new NativeWidgetAura(&aura_child);
  aura_child.Init(std::move(child_params));
  aura_child.Show();

  EXPECT_EQ(2, parent_stub->within_toplevel_count());
  EXPECT_TRUE(parent_host->IsActive());
  EXPECT_TRUE(aura_child.IsActive());
  EXPECT_FALSE(parent_widget->IsActive());
  EXPECT_TRUE(recorder.changes().empty());

  aura_child.CloseNow();
  EXPECT_TRUE(parent_widget->IsActive());
  EXPECT_EQ(std::vector<bool>{true}, recorder.changes());

  {
    base::test::ScopedFeatureList disable_bubbles;
    disable_bubbles.InitAndDisableFeature(
        features::kOzoneBubblesUsePlatformWidgets);
    parent_host->Deactivate();
    dispatch_click(parent_host, 20);
    EXPECT_EQ(2, parent_stub->within_toplevel_count());
  }
  parent_host->Deactivate();
  parent_widget->Close();
  wm::GetActivationClient(parent_host->window())
      ->ActivateWindow(parent_widget->GetNativeWindow());
  EXPECT_EQ(2, parent_stub->within_toplevel_count());
  parent_widget->CloseNow();
}

TEST_F(DesktopWindowTreeHostPlatformImplTest, RequestUnadjustedMovement) {
  class TestWaylandToplevelStubWindow : public ui::StubWindow,
                                        public ui::WaylandToplevelExtension {
   public:
    TestWaylandToplevelStubWindow(ui::PlatformWindowDelegate* delegate,
                                  gfx::AcceleratedWidget widget)
        : ui::StubWindow(gfx::Rect(100, 100, 100, 100)) {
      SetWaylandToplevelExtension(this, this);
      InitDelegateWithWidget(delegate, widget);
    }

    void set_supports_pointer_lock(bool supported) {
      supports_pointer_lock_ = supported;
    }
    const std::vector<bool>& unadjusted_calls() const {
      return unadjusted_calls_;
    }

    // ui::WaylandToplevelExtension:
    void StartWindowDraggingSessionIfNeeded(ui::mojom::DragEventSource,
                                            bool) override {}
    bool SupportsPointerLock() override { return supports_pointer_lock_; }
    void LockPointer(bool) override {}
    void SetUseUnadjustedMovement(bool enabled) override {
      unadjusted_calls_.push_back(enabled);
    }
    void SetAppmenu(const std::string&, const std::string&) override {}
    void UnsetAppmenu() override {}

    base::WeakPtr<TestWaylandToplevelStubWindow> AsWeakPtr() {
      return weak_factory_.GetWeakPtr();
    }

   private:
    bool supports_pointer_lock_ = false;
    std::vector<bool> unadjusted_calls_;
    base::WeakPtrFactory<TestWaylandToplevelStubWindow> weak_factory_{this};
  };

  class ScopedFactory : public aura::WindowTreeHostPlatform::
                            PlatformWindowFactoryDelegateForTesting {
   public:
    ScopedFactory() {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          this);
    }
    ~ScopedFactory() override {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          nullptr);
    }
    std::unique_ptr<ui::PlatformWindow> Create(
        aura::WindowTreeHostPlatform* host) override {
      auto stub =
          std::make_unique<TestWaylandToplevelStubWindow>(host, ++next_widget_);
      last_stub_ = stub->AsWeakPtr();
      return stub;
    }
    TestWaylandToplevelStubWindow* last_stub() const {
      return last_stub_.get();
    }

   private:
    gfx::AcceleratedWidget next_widget_ = gfx::kNullAcceleratedWidget;
    base::WeakPtr<TestWaylandToplevelStubWindow> last_stub_;
  } factory;

  auto widget = std::make_unique<Widget>();
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto* native_widget = new DesktopNativeWidgetAura(widget.get());
  params.native_widget = native_widget;
  auto* host = new DesktopWindowTreeHostLinux(widget.get(), native_widget);
  params.desktop_window_tree_host = host;
  widget->Init(std::move(params));
  TestWaylandToplevelStubWindow* stub = factory.last_stub();
  ASSERT_TRUE(stub);

  aura::WindowTreeHost* window_tree_host = host;

  // Unsupported when compositor lacks pointer lock.
  EXPECT_EQ(nullptr, window_tree_host->RequestUnadjustedMovement());
  EXPECT_TRUE(stub->unadjusted_calls().empty());

  // Overlapping scoped handles refcount enabling on 0->1 and disabling on 1->0.
  stub->set_supports_pointer_lock(true);
  {
    auto first = window_tree_host->RequestUnadjustedMovement();
    ASSERT_NE(nullptr, first);
    EXPECT_EQ(std::vector<bool>({true}), stub->unadjusted_calls());

    auto second = window_tree_host->RequestUnadjustedMovement();
    ASSERT_NE(nullptr, second);
    EXPECT_EQ(std::vector<bool>({true}), stub->unadjusted_calls());

    first.reset();
    EXPECT_EQ(std::vector<bool>({true}), stub->unadjusted_calls());
  }
  EXPECT_EQ(std::vector<bool>({true, false}), stub->unadjusted_calls());

  // Destroying the host before the scoped handle must not UAF.
  auto scoped = window_tree_host->RequestUnadjustedMovement();
  ASSERT_NE(nullptr, scoped);
  widget->CloseNow();
  widget.reset();
  scoped.reset();
}

TEST_F(DesktopWindowTreeHostPlatformImplTest, InitModalTypeSetsSystemModal) {
  class TestModalStubWindow : public ui::StubWindow,
                              public ui::SystemModalExtension {
   public:
    TestModalStubWindow(ui::PlatformWindowDelegate* delegate,
                        gfx::AcceleratedWidget widget)
        : ui::StubWindow(delegate, false, gfx::Rect(0, 0, 100, 100)) {
      SetSystemModalExtension(this, this);
      delegate->OnAcceleratedWidgetAvailable(widget);
    }

    void SetSystemModal(bool modal) override { modal_calls_.push_back(modal); }
    const std::vector<bool>& modal_calls() const { return modal_calls_; }
    base::WeakPtr<TestModalStubWindow> AsWeakPtr() {
      return weak_factory_.GetWeakPtr();
    }

   private:
    std::vector<bool> modal_calls_;
    base::WeakPtrFactory<TestModalStubWindow> weak_factory_{this};
  };

  class ScopedFactory : public aura::WindowTreeHostPlatform::
                            PlatformWindowFactoryDelegateForTesting {
   public:
    ScopedFactory() {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          this);
    }
    ~ScopedFactory() override {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          nullptr);
    }
    std::unique_ptr<ui::PlatformWindow> Create(
        aura::WindowTreeHostPlatform* host) override {
      auto stub = std::make_unique<TestModalStubWindow>(host, ++next_widget_);
      last_stub_ = stub->AsWeakPtr();
      return stub;
    }
    TestModalStubWindow* last_stub() const { return last_stub_.get(); }

   private:
    gfx::AcceleratedWidget next_widget_ = gfx::kNullAcceleratedWidget;
    base::WeakPtr<TestModalStubWindow> last_stub_;
  } factory;

  struct Case {
    ui::mojom::ModalType modal_type;
    std::vector<bool> expected_calls;
  };
  const Case kCases[] = {
      {ui::mojom::ModalType::kNone, {}},
      {ui::mojom::ModalType::kChild, {}},
      {ui::mojom::ModalType::kWindow, {true}},
      {ui::mojom::ModalType::kSystem, {true}},
  };

  for (const auto& test_case : kCases) {
    Widget widget;
    auto delegate = std::make_unique<WidgetDelegate>();
    delegate->SetModalType(test_case.modal_type);
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    params.delegate = delegate.get();
    auto* native_widget = new DesktopNativeWidgetAura(&widget);
    params.native_widget = native_widget;
    params.desktop_window_tree_host =
        new DesktopWindowTreeHostLinux(&widget, native_widget);
    widget.Init(std::move(params));

    ASSERT_TRUE(factory.last_stub());
    EXPECT_EQ(test_case.expected_calls, factory.last_stub()->modal_calls());
    widget.CloseNow();
  }
}

// The input region follows the content window's targeter only once the host is
// told that the hit-test area changed.
TEST_F(DesktopWindowTreeHostPlatformImplTest,
       OnWindowHitTestAreaChangedUpdatesInputRegion) {
  using InputRegion = std::optional<std::vector<gfx::Rect>>;

  class RecordingStubWindow : public ui::StubWindow {
   public:
    RecordingStubWindow(ui::PlatformWindowDelegate* delegate,
                        InputRegion& last_region)
        : ui::StubWindow(gfx::Rect(100, 100, 100, 100)),
          last_region_(last_region) {
      InitDelegateWithWidget(delegate, gfx::AcceleratedWidget{1});
    }
    // ui::PlatformWindow:
    void SetInputRegion(InputRegion region_px) override {
      *last_region_ = std::move(region_px);
    }

   private:
    const raw_ref<InputRegion> last_region_;
  };

  class ScopedFactory : public aura::WindowTreeHostPlatform::
                            PlatformWindowFactoryDelegateForTesting {
   public:
    ScopedFactory() {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          this);
    }
    ~ScopedFactory() override {
      aura::WindowTreeHostPlatform::SetPlatformWindowFactoryDelegateForTesting(
          nullptr);
    }
    std::unique_ptr<ui::PlatformWindow> Create(
        aura::WindowTreeHostPlatform* host) override {
      return std::make_unique<RecordingStubWindow>(host, input_region_px_);
    }
    const InputRegion& input_region_px() const { return input_region_px_; }

   private:
    InputRegion input_region_px_;
  } factory;

  auto widget = std::make_unique<Widget>();
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  auto* native_widget = new DesktopNativeWidgetAura(widget.get());
  params.native_widget = native_widget;
  auto* host_linux =
      new DesktopWindowTreeHostLinux(widget.get(), native_widget);
  params.desktop_window_tree_host = host_linux;
  params.remove_standard_frame = true;
  params.bounds = gfx::Rect(100, 100, 100, 100);
  widget->Init(std::move(params));
  widget->Show();

  aura::Window* content_window = widget->GetNativeView();
  ASSERT_FALSE(content_window->bounds().IsEmpty());
  aura::WindowTreeHost* host = widget->GetNativeWindow()->GetHost();
  auto region_for = [&](const gfx::Insets& insets) -> InputRegion {
    gfx::Rect rect = content_window->bounds();
    rect.Inset(insets);
    return std::vector<gfx::Rect>{host_linux->ConvertRectToPixels(rect)};
  };

  const gfx::Insets first_insets = gfx::Insets::TLBR(10, 20, 30, 40);
  content_window->SetEventTargeter(std::make_unique<aura::WindowTargeter>());
  content_window->targeter()->SetInsets(first_insets);
  EXPECT_FALSE(factory.input_region_px().has_value());
  host->OnWindowHitTestAreaChanged();
  EXPECT_EQ(region_for(first_insets), factory.input_region_px());

  const gfx::Insets second_insets = gfx::Insets::TLBR(1, 2, 3, 4);
  content_window->targeter()->SetInsets(second_insets);
  EXPECT_EQ(region_for(first_insets), factory.input_region_px());
  host->OnWindowHitTestAreaChanged();
  EXPECT_EQ(region_for(second_insets), factory.input_region_px());

  // Without a targeter, the whole window takes input.
  content_window->SetEventTargeter(nullptr);
  host->OnWindowHitTestAreaChanged();
  EXPECT_FALSE(factory.input_region_px().has_value());

  widget->CloseNow();
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace views
