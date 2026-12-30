// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/x11/x11_window.h"

#include <sys/socket.h>

#include <algorithm>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/base/x/test/x11_property_change_waiter.h"
#include "ui/base/x/x11_util.h"
#include "ui/display/display_switches.h"
#include "ui/display/screen_base.h"
#include "ui/display/test/test_screen.h"
#include "ui/events/devices/x11/touch_factory_x11.h"
#include "ui/events/event.h"
#include "ui/events/platform/x11/x11_event_source.h"
#include "ui/events/test/events_test_utils_x11.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/sync.h"
#include "ui/gfx/x/wm_sync.h"
#include "ui/gfx/x/xproto.h"
#include "ui/ozone/test/mock_platform_window_delegate.h"
#include "ui/platform_window/extensions/x11_extension_delegate.h"

namespace ui {

namespace {

constexpr int kPointerDeviceId = 1;

using BoundsChange = PlatformWindowDelegate::BoundsChange;

class TestPlatformWindowDelegate : public PlatformWindowDelegate {
 public:
  TestPlatformWindowDelegate() = default;
  TestPlatformWindowDelegate(const TestPlatformWindowDelegate&) = delete;
  TestPlatformWindowDelegate& operator=(const TestPlatformWindowDelegate&) =
      delete;
  ~TestPlatformWindowDelegate() override = default;

  gfx::AcceleratedWidget widget() const { return widget_; }
  PlatformWindowState state() const { return state_; }
  int state_change_count() const { return state_change_count_; }

  void WaitForBoundsChange(
      const PlatformWindowDelegate::BoundsChange& expected_change) {
    if (expected_change_ == expected_change)
      return;
    expected_change_ = expected_change;
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  // PlatformWindowDelegate:
  void OnBoundsChanged(
      const PlatformWindowDelegate::BoundsChange& change) override {
    changed_ = change;
    size_px_ = window_->GetBoundsInPixels().size();
    if (!quit_closure_.is_null() && changed_ == expected_change_)
      std::move(quit_closure_).Run();
  }
  void OnDamageRect(const gfx::Rect& damaged_region) override {}
  void DispatchEvent(Event* event) override {}
  void OnCloseRequest() override {}
  void OnClosed() override { window_ = nullptr; }
  void OnWindowStateChanged(PlatformWindowState old_state,
                            PlatformWindowState new_state) override {
    state_ = new_state;
    ++state_change_count_;
  }
  void OnLostCapture() override {}
  void OnAcceleratedWidgetAvailable(gfx::AcceleratedWidget widget) override {
    widget_ = widget;
  }
  void OnWillDestroyAcceleratedWidget() override {}
  void OnAcceleratedWidgetDestroyed() override {
    widget_ = gfx::kNullAcceleratedWidget;
  }
  void OnActivationChanged(bool active) override {}
  void OnCursorUpdate() override {}
  SkPath GetWindowMaskForWindowShapeInPixels() override {
    int right = size_px_.width();
    int bottom = size_px_.height();

    return SkPath::Polygon(
        {
            SkPoint(0, 0),
            SkPoint(0, bottom),
            SkPoint(right, bottom),
            SkPoint(right, 10),
            SkPoint(right - 10, 10),
            SkPoint(right - 10, 0),
        },
        /*isClosed=*/true);
  }

  gfx::Insets CalculateInsetsInDIP(
      PlatformWindowState window_state) const override {
    return (window_state == PlatformWindowState::kNormal ||
            window_state == PlatformWindowState::kUnknown)
               ? insets_
               : gfx::Insets();
  }

  bool CanMaximize() const override { return can_maximize_; }

  void set_window(X11Window* window) { window_ = window; }
  void set_insets(const gfx::Insets& insets) { insets_ = insets; }
  void set_can_maximize(bool can_maximize) { can_maximize_ = can_maximize; }

 private:
  raw_ptr<X11Window> window_ = nullptr;
  gfx::Insets insets_;
  bool can_maximize_ = false;
  gfx::AcceleratedWidget widget_ = gfx::kNullAcceleratedWidget;
  PlatformWindowState state_ = PlatformWindowState::kUnknown;
  int state_change_count_ = 0;
  PlatformWindowDelegate::BoundsChange changed_{false};
  gfx::Size size_px_;
  PlatformWindowDelegate::BoundsChange expected_change_{false};

  // Ends the run loop.
  base::OnceClosure quit_closure_;
};

class ShapedX11ExtensionDelegate : public X11ExtensionDelegate {
 public:
  ShapedX11ExtensionDelegate() = default;
  ~ShapedX11ExtensionDelegate() override = default;

  void set_guessed_bounds(const gfx::Rect& guessed_bounds_px) {
    guessed_bounds_px_ = guessed_bounds_px;
  }

  void OnLostMouseGrab() override {}
#if BUILDFLAG(USE_ATK)
  bool OnAtkKeyEvent(AtkKeyEventStruct* atk_key_event,
                     bool transient) override {
    return false;
  }
#endif
  bool IsOverrideRedirect(const X11Extension& x11_extension) const override {
    return false;
  }
  gfx::Rect GetGuessedFullScreenSizeInPx() const override {
    return guessed_bounds_px_;
  }

 private:
  gfx::Rect guessed_bounds_px_;
};

// Blocks till the window state hint, |hint|, is set or unset.
class WMStateWaiter : public X11PropertyChangeWaiter {
 public:
  WMStateWaiter(x11::Window window, const char* hint, bool wait_till_set)
      : X11PropertyChangeWaiter(window, "_NET_WM_STATE"),
        hint_(hint),
        wait_till_set_(wait_till_set) {}
  WMStateWaiter(const WMStateWaiter&) = delete;
  WMStateWaiter& operator=(const WMStateWaiter&) = delete;
  ~WMStateWaiter() override = default;

 private:
  // X11PropertyChangeWaiter:
  bool ShouldKeepOnWaiting() override {
    std::vector<x11::Atom> hints;
    auto* connection = x11::Connection::Get();
    if (connection->GetArrayProperty(
            xwindow(), connection->GetAtom("_NET_WM_STATE"), &hints)) {
      return std::ranges::contains(hints, connection->GetAtom(hint_)) !=
             wait_till_set_;
    }
    return true;
  }

  // The name of the hint to wait to get set or unset.
  const char* hint_;

  // Whether we are waiting for |hint| to be set or unset.
  bool wait_till_set_;
};

class TestScreen : public display::ScreenBase {
 public:
  TestScreen() {
    ProcessDisplayChanged(display::Display(display::kDefaultDisplayId), true);
  }
  ~TestScreen() override = default;
  TestScreen(const TestScreen& screen) = delete;
  TestScreen& operator=(const TestScreen& screen) = delete;

  void SetScaleAndBoundsForPrimaryDisplay(float scale,
                                          const gfx::Rect& bounds_in_pixels) {
    auto display = GetPrimaryDisplay();
    display.SetScaleAndBounds(scale, bounds_in_pixels);
    ProcessDisplayChanged(display, true);
  }
};

class DestructionWindowDelegate : public TestPlatformWindowDelegate {
 public:
  DestructionWindowDelegate() = default;
  ~DestructionWindowDelegate() override = default;

  void set_window(std::unique_ptr<X11Window> window) {
    window_ = std::move(window);
  }

  void OnActivationChanged(bool active) override {
    // Synchronously destroy the window.
    window_.reset();
  }

 private:
  std::unique_ptr<X11Window> window_;
};

class ActivationTrackingWindowDelegate : public TestPlatformWindowDelegate {
 public:
  ActivationTrackingWindowDelegate() = default;
  ~ActivationTrackingWindowDelegate() override = default;

  bool active() const { return active_; }
  int lost_capture_count() const { return lost_capture_count_; }

  // PlatformWindowDelegate:
  void OnActivationChanged(bool active) override { active_ = active; }
  void OnLostCapture() override { ++lost_capture_count_; }

 private:
  bool active_ = false;
  int lost_capture_count_ = 0;
};

// Returns the list of rectangles which describe |window|'s bounding region via
// the X shape extension.
std::vector<gfx::Rect> GetShapeRects(x11::Window window) {
  std::vector<gfx::Rect> shape_vector;
  if (auto shape = x11::Connection::Get()
                       ->shape()
                       .GetRectangles({window, x11::Shape::Sk::Bounding})
                       .Sync()) {
    for (const auto& rect : shape->rectangles)
      shape_vector.emplace_back(rect.x, rect.y, rect.width, rect.height);
  }
  return shape_vector;
}

// Returns the list of rectangles which describe |window|'s input region via the
// X shape extension.
std::vector<gfx::Rect> GetInputShapeRects(x11::Window window) {
  std::vector<gfx::Rect> shape_vector;
  if (auto shape = x11::Connection::Get()
                       ->shape()
                       .GetRectangles({window, x11::Shape::Sk::Input})
                       .Sync()) {
    shape_vector.reserve(shape->rectangles.size());
    for (const auto& rect : shape->rectangles) {
      shape_vector.emplace_back(rect.x, rect.y, rect.width, rect.height);
    }
  }
  return shape_vector;
}

// Returns true if one of |rects| contains point (x,y).
bool ShapeRectContainsPoint(const std::vector<gfx::Rect>& shape_rects,
                            int x,
                            int y) {
  gfx::Point point(x, y);
  return std::ranges::any_of(
      shape_rects, [&point](const auto& rect) { return rect.Contains(point); });
}

}  // namespace

class X11WindowTest : public testing::Test {
 public:
  X11WindowTest()
      : task_env_(std::make_unique<base::test::TaskEnvironment>(
            base::test::TaskEnvironment::MainThreadType::UI)) {}
  X11WindowTest(const X11WindowTest&) = delete;
  X11WindowTest& operator=(const X11WindowTest&) = delete;
  ~X11WindowTest() override = default;

  void SetUp() override {
    auto* connection = x11::Connection::Get();
    event_source_ = std::make_unique<X11EventSource>(connection);

    std::vector<int> pointer_devices;
    pointer_devices.push_back(kPointerDeviceId);
    ui::TouchFactory::GetInstance()->SetPointerDeviceForTest(pointer_devices);

    // X11 requires display::Screen instance.
    test_screen_.emplace();
    display::Screen::SetScreenInstance(&test_screen_.value());

    // Make X11 synchronous for our display connection. This does not force the
    // window manager to behave synchronously.
    connection->SynchronizeForTest(true);
  }

 protected:
  void TearDown() override {
    x11::Connection::Get()->SynchronizeForTest(false);
    display::Screen::SetScreenInstance(nullptr);
    test_screen_.reset();
  }

  std::unique_ptr<X11Window> CreateX11Window(
      PlatformWindowDelegate* delegate,
      const gfx::Rect& bounds,
      X11ExtensionDelegate* x11_extension_delegate) {
    PlatformWindowInitProperties init_params(bounds);
    init_params.x11_extension_delegate = x11_extension_delegate;
    auto window = std::make_unique<X11Window>(delegate);
    window->Initialize(std::move(init_params));
    // Remove native frame so that X server doesn't change our bounds.
    window->SetUseNativeFrame(false);
    return window;
  }

  // Runs the tasks that are already posted to the current sequence.
  void RunPendingTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void DispatchCrossingEvent(x11::Window window,
                             bool enter,
                             x11::NotifyMode mode,
                             x11::NotifyDetail detail) {
    x11::CrossingEvent crossing_event;
    crossing_event.opcode = enter ? x11::CrossingEvent::EnterNotify
                                  : x11::CrossingEvent::LeaveNotify;
    crossing_event.event = window;
    crossing_event.root = x11::Connection::Get()->default_root();
    // Set CROSSING_FLAG_FOCUS: the focus is the PointerRoot or an ancestor.
    crossing_event.same_screen_focus = 1;
    crossing_event.mode = mode;
    crossing_event.detail = detail;
    x11::Event xev(false, std::move(crossing_event));
    x11::Connection::Get()->DispatchEvent(xev);
  }

  void DispatchSingleEventToWidget(x11::Event* x11_event, x11::Window window) {
    auto* device_event = x11_event->As<x11::Input::DeviceEvent>();
    DCHECK(device_event);
    device_event->event = window;
    x11::Connection::Get()->DispatchEvent(*x11_event);
  }

 private:
  std::unique_ptr<base::test::TaskEnvironment> task_env_;
  std::unique_ptr<X11EventSource> event_source_;

  std::optional<TestScreen> test_screen_;
};

// Returns the value of _GTK_FRAME_EXTENTS on |window|, or an empty vector if
// the property is not set.
std::vector<uint32_t> GetGtkFrameExtents(x11::Window window) {
  std::vector<uint32_t> extents;
  auto* connection = x11::Connection::Get();
  connection->GetArrayProperty(
      window, connection->GetAtom("_GTK_FRAME_EXTENTS"), &extents);
  return extents;
}

// Switching between the system title bar and the custom frame must update
// _GTK_FRAME_EXTENTS and keep the area inside the client-side decorations
// unchanged. https://crbug.com/394152435
TEST_F(X11WindowTest, FrameTypeChangeUpdatesDecorationInsets) {
  TestPlatformWindowDelegate delegate;
  constexpr gfx::Insets kInsets = gfx::Insets::TLBR(19, 22, 25, 22);
  delegate.set_insets(kInsets);
  constexpr gfx::Rect kBounds(100, 80, 1000, 700);
  auto window = CreateX11Window(&delegate, kBounds, nullptr);
  delegate.set_window(window.get());

  // Before the window is mapped, the initial bounds already include the
  // insets of the current frame, so a frame type change must not adjust them.
  window->OnFrameTypeChanged();
  EXPECT_EQ(kBounds, window->GetBoundsInPixels());

  window->Show(false);
  const x11::Window x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  EXPECT_EQ(kBounds, window->GetBoundsInPixels());

  if (!window->CanSetDecorationInsets()) {
    // Without a window manager that supports _GTK_FRAME_EXTENTS (e.g. on Xvfb
    // without one), the property is never set and the bounds never change.
    EXPECT_TRUE(GetGtkFrameExtents(x11_window).empty());
    delegate.set_insets(gfx::Insets());
    window->OnFrameTypeChanged();
    EXPECT_TRUE(GetGtkFrameExtents(x11_window).empty());
    EXPECT_EQ(kBounds, window->GetBoundsInPixels());
    delegate.set_insets(kInsets);
    window->OnFrameTypeChanged();
    EXPECT_TRUE(GetGtkFrameExtents(x11_window).empty());
    EXPECT_EQ(kBounds, window->GetBoundsInPixels());
    delegate.set_window(nullptr);
    return;
  }

  EXPECT_EQ(std::vector<uint32_t>({22, 22, 19, 25}),
            GetGtkFrameExtents(x11_window));

  // Switch to the system title bar: the new frame has no client-side shadow.
  delegate.set_insets(gfx::Insets());
  window->OnFrameTypeChanged();
  EXPECT_TRUE(GetGtkFrameExtents(x11_window).empty());
  gfx::Rect visible_bounds = kBounds;
  visible_bounds.Inset(kInsets);
  EXPECT_EQ(visible_bounds, window->GetBoundsInPixels());

  // Switch back to the custom frame: the original bounds are restored.
  delegate.set_insets(kInsets);
  window->OnFrameTypeChanged();
  EXPECT_EQ(std::vector<uint32_t>({22, 22, 19, 25}),
            GetGtkFrameExtents(x11_window));
  EXPECT_EQ(kBounds, window->GetBoundsInPixels());

  // No change in the insets leaves the bounds alone.
  window->OnFrameTypeChanged();
  EXPECT_EQ(kBounds, window->GetBoundsInPixels());

  delegate.set_window(nullptr);
}

// Windows that can't be maximized must not advertise the maximize function in
// _MOTIF_WM_HINTS, or window managers like Muffin edge-tile them, e.g. a
// Picture-in-Picture window dragged to a screen edge.
// https://crbug.com/41399355
TEST_F(X11WindowTest, MotifHintsOmitMaximizeWhenCannotMaximize) {
  constexpr uint32_t kMwmHintsFunctions = 1u << 0;
  constexpr uint32_t kMwmFuncMaximize = 1u << 4;
  auto get_motif_hints = [](x11::Window window) {
    std::vector<uint32_t> hints;
    auto* connection = x11::Connection::Get();
    connection->GetArrayProperty(window, connection->GetAtom("_MOTIF_WM_HINTS"),
                                 &hints);
    return hints;
  };

  TestPlatformWindowDelegate delegate;
  delegate.set_can_maximize(false);
  auto window =
      CreateX11Window(&delegate, gfx::Rect(10, 10, 100, 100), nullptr);
  const x11::Window x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  std::vector<uint32_t> hints = get_motif_hints(x11_window);
  ASSERT_EQ(5u, hints.size());
  EXPECT_TRUE(hints[0] & kMwmHintsFunctions);
  EXPECT_FALSE(hints[1] & kMwmFuncMaximize);
  EXPECT_NE(0u, hints[1]);

  // Once the window can be maximized, no function restrictions are set.
  delegate.set_can_maximize(true);
  window->SizeConstraintsChanged();
  hints = get_motif_hints(x11_window);
  ASSERT_EQ(5u, hints.size());
  EXPECT_FALSE(hints[0] & kMwmHintsFunctions);
}

// Minimizing a window must leave _GTK_FRAME_EXTENTS at the pre-minimize value:
// shadow extents when minimized from normal (https://crbug.com/40848605) and
// unset when minimized from maximized (https://crbug.com/40811985).
TEST_F(X11WindowTest, MinimizePreservesDecorationInsets) {
  auto* connection = x11::Connection::Get();
  auto supported_hints = connection->SetExtraWmSupportedHintsForTesting(
      {connection->GetAtom("_GTK_FRAME_EXTENTS")});

  TestPlatformWindowDelegate delegate;
  constexpr gfx::Insets kInsets = gfx::Insets::TLBR(19, 22, 25, 22);
  delegate.set_insets(kInsets);
  auto window =
      CreateX11Window(&delegate, gfx::Rect(100, 80, 900, 600), nullptr);
  delegate.set_window(window.get());
  window->Show(false);
  {
    base::RunLoop run_loop;
    x11::WmSync wm_sync(connection, run_loop.QuitClosure(),
                        /*sync_with_wm=*/true);
    run_loop.Run();
  }
  connection->Sync();
  connection->DispatchAll();
  const auto x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);
  ASSERT_TRUE(window->CanSetDecorationInsets());
  EXPECT_EQ(std::vector<uint32_t>({22, 22, 19, 25}),
            GetGtkFrameExtents(x11_window));

  const x11::Atom net_wm_state = connection->GetAtom("_NET_WM_STATE");
  const x11::Atom hidden = connection->GetAtom("_NET_WM_STATE_HIDDEN");
  const x11::Atom max_horz =
      connection->GetAtom("_NET_WM_STATE_MAXIMIZED_HORZ");
  const x11::Atom max_vert =
      connection->GetAtom("_NET_WM_STATE_MAXIMIZED_VERT");
  auto set_wm_state = [&](const std::vector<x11::Atom>& atoms) {
    if (atoms.empty()) {
      connection->DeleteProperty(x11_window, net_wm_state);
    } else {
      connection->SetArrayProperty(x11_window, net_wm_state, x11::Atom::ATOM,
                                   atoms);
    }
    connection->Sync();
    connection->DispatchAll();
  };

  // Normal -> Minimized -> Normal: shadow extents stay published throughout.
  set_wm_state({hidden});
  EXPECT_EQ(PlatformWindowState::kMinimized, window->GetPlatformWindowState());
  EXPECT_EQ(std::vector<uint32_t>({22, 22, 19, 25}),
            GetGtkFrameExtents(x11_window));

  set_wm_state({});
  EXPECT_EQ(PlatformWindowState::kNormal, window->GetPlatformWindowState());
  EXPECT_EQ(std::vector<uint32_t>({22, 22, 19, 25}),
            GetGtkFrameExtents(x11_window));

  // Maximized -> Minimized: extents are cleared on maximize and stay unset
  // while minimized (X11 keeps MAXIMIZED_* alongside HIDDEN).
  set_wm_state({max_horz, max_vert});
  EXPECT_EQ(PlatformWindowState::kMaximized, window->GetPlatformWindowState());
  EXPECT_TRUE(GetGtkFrameExtents(x11_window).empty());

  set_wm_state({max_horz, max_vert, hidden});
  EXPECT_EQ(PlatformWindowState::kMinimized, window->GetPlatformWindowState());
  EXPECT_TRUE(GetGtkFrameExtents(x11_window).empty());

  delegate.set_window(nullptr);
}

// https://crbug.com/898742: Test is flaky.
TEST_F(X11WindowTest, DISABLED_Shape) {
  if (!IsShapeExtensionAvailable())
    return;

  // 1) Test setting the window shape via the ShapedX11ExtensionDelegate. This
  // technique is used to get rounded corners on Chrome windows when not using
  // the native window frame.
  TestPlatformWindowDelegate delegate;
  ShapedX11ExtensionDelegate x11_extension_delegate;
  constexpr gfx::Rect bounds(100, 100, 100, 100);
  auto window = CreateX11Window(&delegate, bounds, &x11_extension_delegate);
  delegate.set_window(window.get());
  window->Show(false);

  const x11::Window x11_window = window->window();
  ASSERT_TRUE(x11_window != x11::Window::None);

  // Force PlatformWindowDelegate::OnBoundsChanged.
  window->SetBoundsInPixels(bounds);
  // Force update the window region.
  window->ResetWindowRegion();

  auto* connection = x11::Connection::Get();
  connection->DispatchAll();

  std::vector<gfx::Rect> shape_rects = GetShapeRects(x11_window);
  ASSERT_FALSE(shape_rects.empty());

  // The widget was supposed to be 100x100, but the WM might have ignored this
  // suggestion.
  int window_width = window->GetBoundsInPixels().width();
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, window_width - 15, 5));
  EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, window_width - 5, 5));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, window_width - 5, 15));
  EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, window_width + 5, 15));

  // Changing window's size should update the shape.
  window->SetBoundsInPixels(gfx::Rect(100, 100, 200, 200));
  // Force update the window region.
  window->ResetWindowRegion();
  connection->DispatchAll();

  if (window->GetBoundsInPixels().width() == 200) {
    shape_rects = GetShapeRects(x11_window);
    ASSERT_FALSE(shape_rects.empty());
    EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 85, 5));
    EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 95, 5));
    EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 185, 5));
    EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, 195, 5));
    EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 195, 15));
    EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, 205, 15));
  }

  if (connection->WmSupportsHint(
          connection->GetAtom("_NET_WM_STATE_MAXIMIZED_VERT"))) {
    // The shape should be changed to a rectangle which fills the entire screen
    // when |widget1| is maximized.
    {
      WMStateWaiter waiter(x11_window, "_NET_WM_STATE_MAXIMIZED_VERT", true);
      window->Maximize();
      waiter.Wait();
    }

    // Ensure that the task which is posted when a window is resized is run.
    base::RunLoop().RunUntilIdle();

    // xvfb does not support Xrandr so we cannot check the maximized window's
    // bounds.
    auto geometry = connection->GetGeometry(x11_window).Sync();
    auto maximized_width = geometry ? geometry->width : 0;

    shape_rects = GetShapeRects(x11_window);
    ASSERT_FALSE(shape_rects.empty());
    EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, maximized_width - 1, 5));
    EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, maximized_width - 1, 15));
  }

  // 2) Test setting the window shape via PlatformWindow::SetShape().
  auto shape_region = std::make_unique<std::vector<gfx::Rect>>();
  shape_region->emplace_back(10, 0, 90, 10);
  shape_region->emplace_back(0, 10, 10, 90);
  shape_region->emplace_back(10, 10, 90, 90);

  TestPlatformWindowDelegate delegate2;
  constexpr gfx::Rect bounds2(30, 80, 800, 600);
  auto window2 = CreateX11Window(&delegate2, bounds2, nullptr);
  window2->Show(false);

  const x11::Window x11_window2 = window2->window();
  ASSERT_TRUE(x11_window2 != x11::Window::None);

  gfx::Transform transform;
  transform.Scale(1.0f, 1.0f);
  window2->SetShape(std::move(shape_region), transform);

  connection->DispatchAll();

  shape_rects = GetShapeRects(x11_window2);
  ASSERT_FALSE(shape_rects.empty());
  EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, 5, 5));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 15, 5));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 95, 15));
  EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, 105, 15));

  // Changing the windows's size should not affect the shape.
  window2->SetBoundsInPixels(gfx::Rect(100, 100, 200, 200));
  shape_rects = GetShapeRects(x11_window2);
  ASSERT_FALSE(shape_rects.empty());
  EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, 5, 5));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 15, 5));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 95, 15));
  EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, 105, 15));

  // Setting the shape to nullptr resets the shape back to the entire
  // window bounds.
  window2->SetShape(nullptr, transform);
  shape_rects = GetShapeRects(x11_window2);
  ASSERT_FALSE(shape_rects.empty());
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 5, 5));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 15, 5));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 95, 15));
  EXPECT_TRUE(ShapeRectContainsPoint(shape_rects, 105, 15));
  EXPECT_FALSE(ShapeRectContainsPoint(shape_rects, 500, 500));
}

// A single-rectangle input region must be applied as one XShape rectangle, and
// nullopt must reset it back to the whole window.
TEST_F(X11WindowTest, SetInputRegion) {
  if (!IsShapeExtensionAvailable()) {
    return;
  }

  TestPlatformWindowDelegate delegate;
  constexpr gfx::Rect kBounds(30, 80, 800, 600);
  auto window = CreateX11Window(&delegate, kBounds, nullptr);
  delegate.set_window(window.get());
  window->Show(false);

  const x11::Window x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_TRUE(x11_window != x11::Window::None);

  auto* connection = x11::Connection::Get();
  connection->DispatchAll();

  window->SetInputRegion(std::vector<gfx::Rect>{{10, 10, 100, 100}});
  connection->DispatchAll();

  std::vector<gfx::Rect> input_rects = GetInputShapeRects(x11_window);
  ASSERT_FALSE(input_rects.empty());
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 10, 10));
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 109, 109));
  EXPECT_FALSE(ShapeRectContainsPoint(input_rects, 9, 9));
  EXPECT_FALSE(ShapeRectContainsPoint(input_rects, 110, 110));

  window->SetInputRegion(std::nullopt);
  connection->DispatchAll();

  input_rects = GetInputShapeRects(x11_window);
  ASSERT_FALSE(input_rects.empty());
  const gfx::Size window_size = window->GetBoundsInPixels().size();
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 0, 0));
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, window_size.width() - 1,
                                     window_size.height() - 1));

  // The delegate outlives the window, so drop its back-pointer first.
  delegate.set_window(nullptr);
}

TEST_F(X11WindowTest, SetInputRegionMultipleRects) {
  if (!IsShapeExtensionAvailable()) {
    return;
  }

  TestPlatformWindowDelegate delegate;
  constexpr gfx::Rect kBounds(30, 80, 800, 600);
  auto window = CreateX11Window(&delegate, kBounds, nullptr);
  delegate.set_window(window.get());
  window->Show(false);

  const x11::Window x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_TRUE(x11_window != x11::Window::None);
  ASSERT_GE(window->GetBoundsInPixels().width(), 350);
  ASSERT_GE(window->GetBoundsInPixels().height(), 350);

  auto* connection = x11::Connection::Get();
  connection->DispatchAll();

  // Deliberately not in YXBanded order.
  window->SetInputRegion(std::vector<gfx::Rect>{
      {300, 300, 50, 50}, {0, 0, 100, 100}, {120, 0, 100, 100}});
  connection->DispatchAll();

  std::vector<gfx::Rect> input_rects = GetInputShapeRects(x11_window);
  ASSERT_FALSE(input_rects.empty());
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 10, 10));
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 130, 10));
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 310, 310));
  EXPECT_FALSE(ShapeRectContainsPoint(input_rects, 110, 10));
  EXPECT_FALSE(ShapeRectContainsPoint(input_rects, 10, 200));
  EXPECT_FALSE(ShapeRectContainsPoint(input_rects, 400, 400));

  window->SetInputRegion(
      std::vector<gfx::Rect>{{0, 0, 100, 100}, {50, 50, 100, 100}});
  connection->DispatchAll();

  input_rects = GetInputShapeRects(x11_window);
  ASSERT_FALSE(input_rects.empty());
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 10, 10));
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 60, 60));
  EXPECT_TRUE(ShapeRectContainsPoint(input_rects, 140, 140));
  EXPECT_FALSE(ShapeRectContainsPoint(input_rects, 160, 160));

  delegate.set_window(nullptr);
}

// A non-empty list of degenerate rectangles produces an empty input region
// rather than resetting it to the whole window.
TEST_F(X11WindowTest, SetInputRegionDegenerateRects) {
  if (!IsShapeExtensionAvailable()) {
    return;
  }

  TestPlatformWindowDelegate delegate;
  constexpr gfx::Rect kBounds(30, 80, 800, 600);
  auto window = CreateX11Window(&delegate, kBounds, nullptr);
  delegate.set_window(window.get());
  window->Show(false);

  const auto x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  auto* connection = x11::Connection::Get();
  connection->DispatchAll();

  // A normal region is observable, so the empty result below is meaningful.
  window->SetInputRegion(std::vector<gfx::Rect>{{10, 10, 100, 100}});
  connection->DispatchAll();
  ASSERT_FALSE(GetInputShapeRects(x11_window).empty());

  window->SetInputRegion(std::vector<gfx::Rect>{{0, 0, 0, 0}});
  connection->DispatchAll();

  EXPECT_TRUE(GetInputShapeRects(x11_window).empty());

  delegate.set_window(nullptr);
}

// A window that doesn't accept events has an empty input region, which
// SetInputRegion() doesn't reset.
TEST_F(X11WindowTest, NoInputRegionWhenNotAcceptingEvents) {
  if (!IsShapeExtensionAvailable()) {
    return;
  }

  TestPlatformWindowDelegate delegate;
  PlatformWindowInitProperties init_params(gfx::Rect(30, 80, 800, 600));
  init_params.accept_events = false;
  auto window = std::make_unique<X11Window>(&delegate);
  window->Initialize(std::move(init_params));
  delegate.set_window(window.get());
  window->Show(false);

  const auto x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  auto* connection = x11::Connection::Get();
  connection->DispatchAll();
  EXPECT_TRUE(GetInputShapeRects(x11_window).empty());

  window->SetInputRegion(std::nullopt);
  connection->DispatchAll();
  EXPECT_TRUE(GetInputShapeRects(x11_window).empty());

  delegate.set_window(nullptr);
}

// Test that the widget reacts on changes in fullscreen state initiated by the
// window manager (e.g. via a window manager accelerator key).
TEST_F(X11WindowTest, WindowManagerTogglesFullscreen) {
  auto* connection = x11::Connection::Get();
  if (!connection->WmSupportsHint(
          connection->GetAtom("_NET_WM_STATE_FULLSCREEN"))) {
    return;
  }

  TestPlatformWindowDelegate delegate;
  ShapedX11ExtensionDelegate x11_extension_delegate;
  constexpr gfx::Rect bounds(100, 100, 100, 100);
  x11_extension_delegate.set_guessed_bounds(bounds);
  auto window = CreateX11Window(&delegate, bounds, &x11_extension_delegate);
  delegate.set_window(window.get());
  x11::Window x11_window = window->window();
  window->Show(false);

  // `WMStateWaiter` reads _NET_WM_STATE directly from the server, so it may
  // observe the window manager's update before `X11Window` has processed the
  // corresponding PropertyNotify. Round-trip and dispatch pending events so
  // `X11Window` sees the latest state before checking it.
  auto sync_and_dispatch = [connection]() {
    connection->Sync();
    connection->DispatchAll();
  };
  sync_and_dispatch();

  EXPECT_NE(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);

  // Window manager entering fullscreen on a normal window should not put the
  // window into browser fullscreen mode (crbug.com/40664422).
  {
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_FULLSCREEN", true);
    ui::SendClientMessage(
        x11_window, ui::GetX11RootWindow(),
        connection->GetAtom("_NET_WM_STATE"),
        {1,
         static_cast<uint32_t>(connection->GetAtom("_NET_WM_STATE_FULLSCREEN")),
         0, 1, 0});
    waiter.Wait();
    sync_and_dispatch();
  }
  EXPECT_NE(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);

  {
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_FULLSCREEN", false);
    ui::SendClientMessage(
        x11_window, ui::GetX11RootWindow(),
        connection->GetAtom("_NET_WM_STATE"),
        {0,
         static_cast<uint32_t>(connection->GetAtom("_NET_WM_STATE_FULLSCREEN")),
         0, 1, 0});
    waiter.Wait();
    sync_and_dispatch();
  }
  EXPECT_NE(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);

  // Enter browser fullscreen mode via SetFullscreen(true).
  {
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_FULLSCREEN", true);
    window->SetFullscreen(true, display::kInvalidDisplayId);
    // An unrelated _NET_WM_STATE update arriving before the WM sets
    // _NET_WM_STATE_FULLSCREEN must not cancel the pending fullscreen state.
    window->UpdateWindowProperties(
        {connection->GetAtom("_NET_WM_STATE_FOCUSED")});
    EXPECT_EQ(window->GetPlatformWindowState(),
              PlatformWindowState::kFullScreen);
    waiter.Wait();
    sync_and_dispatch();
  }
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);

  // Emulate the window manager exiting fullscreen via a window manager
  // accelerator key (crbug.com/40260096). The platform window should exit
  // fullscreen state and notify its delegate.
  {
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_FULLSCREEN", false);
    ui::SendClientMessage(
        x11_window, ui::GetX11RootWindow(),
        connection->GetAtom("_NET_WM_STATE"),
        {0,
         static_cast<uint32_t>(connection->GetAtom("_NET_WM_STATE_FULLSCREEN")),
         0, 1, 0});
    waiter.Wait();
    sync_and_dispatch();
  }

  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kNormal);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kNormal);

  delegate.set_window(nullptr);
}

// Test that minimizing a fullscreen window propagates kMinimized to the
// delegate, and unminimizing restores kFullScreen (crbug.com/574355652).
TEST_F(X11WindowTest, MinimizeAndRestoreFullscreen) {
  auto* connection = x11::Connection::Get();
  if (!connection->WmSupportsHint(
          connection->GetAtom("_NET_WM_STATE_FULLSCREEN"))) {
    return;
  }

  TestPlatformWindowDelegate delegate;
  ShapedX11ExtensionDelegate x11_extension_delegate;
  constexpr gfx::Rect bounds(100, 100, 100, 100);
  x11_extension_delegate.set_guessed_bounds(bounds);
  auto window = CreateX11Window(&delegate, bounds, &x11_extension_delegate);
  delegate.set_window(window.get());
  x11::Window x11_window = window->window();
  window->Show(false);

  auto sync_and_dispatch = [connection]() {
    connection->Sync();
    connection->DispatchAll();
  };
  sync_and_dispatch();

  // Minimizing and unminimizing depend on the window manager's focus and
  // iconify policies, which vary between bots, so simulate the resulting
  // _NET_WM_STATE changes.
  const x11::Atom fullscreen_atom =
      connection->GetAtom("_NET_WM_STATE_FULLSCREEN");
  const x11::Atom hidden_atom = connection->GetAtom("_NET_WM_STATE_HIDDEN");

  // Enter browser fullscreen mode.
  {
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_FULLSCREEN", true);
    window->SetFullscreen(true, display::kInvalidDisplayId);
    // Minimizing and unminimizing before _NET_WM_STATE_FULLSCREEN is applied
    // must not leave the window stuck in kMinimized.
    window->UpdateWindowProperties({hidden_atom});
    window->UpdateWindowProperties({});
    EXPECT_EQ(window->GetPlatformWindowState(),
              PlatformWindowState::kFullScreen);
    EXPECT_NE(delegate.state(), PlatformWindowState::kMinimized);
    waiter.Wait();
    sync_and_dispatch();
  }
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);

  // Minimize while fullscreen: _NET_WM_STATE_HIDDEN is set while
  // _NET_WM_STATE_FULLSCREEN remains set.
  window->UpdateWindowProperties({fullscreen_atom, hidden_atom});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kMinimized);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kMinimized);

  // Unminimize back to fullscreen: _NET_WM_STATE_HIDDEN is cleared while
  // _NET_WM_STATE_FULLSCREEN remains set.
  window->UpdateWindowProperties({fullscreen_atom});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kFullScreen);

  // Minimize again, then unminimize to normal (WM clears both HIDDEN and
  // FULLSCREEN).
  window->UpdateWindowProperties({fullscreen_atom, hidden_atom});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kMinimized);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kMinimized);

  window->UpdateWindowProperties({});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kNormal);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kNormal);

  // External fullscreen on a normal window, minimized and unminimized, must not
  // enter browser fullscreen or get stuck in kMinimized.
  window->UpdateWindowProperties({fullscreen_atom});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kNormal);
  window->UpdateWindowProperties({fullscreen_atom, hidden_atom});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kMinimized);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kMinimized);
  window->UpdateWindowProperties({fullscreen_atom});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kNormal);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kNormal);

  delegate.set_window(nullptr);
}

// Regression test for crbug.com/593824740: exiting and immediately re-entering
// fullscreen must not treat the delayed _NET_WM_STATE_FULLSCREEN removal from
// SetFullscreen(false) as an external WM exit.
TEST_F(X11WindowTest, RapidToggleFullscreen) {
  auto* connection = x11::Connection::Get();
  if (!connection->WmSupportsHint(
          connection->GetAtom("_NET_WM_STATE_FULLSCREEN"))) {
    return;
  }

  TestPlatformWindowDelegate delegate;
  ShapedX11ExtensionDelegate x11_extension_delegate;
  constexpr gfx::Rect bounds(100, 100, 100, 100);
  x11_extension_delegate.set_guessed_bounds(gfx::Rect(0, 0, 800, 600));
  auto window = CreateX11Window(&delegate, bounds, &x11_extension_delegate);
  delegate.set_window(window.get());
  x11::Window x11_window = window->window();
  window->Show(false);

  auto sync_with_wm = [connection]() {
    base::RunLoop run_loop;
    x11::WmSync wm_sync(connection, run_loop.QuitClosure(),
                        /*sync_with_wm=*/true);
    run_loop.Run();
    connection->Sync();
    connection->DispatchAll();
  };
  sync_with_wm();

  // Enter browser fullscreen and wait for the WM to apply it.
  {
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_FULLSCREEN", true);
    window->SetFullscreen(true, display::kInvalidDisplayId);
    waiter.Wait();
    sync_with_wm();
  }
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);
  EXPECT_EQ(window->GetRestoredBoundsInDIP(), bounds);

  // Rapidly exit and re-enter fullscreen before the WM processes the exit.
  const int state_changes_before = delegate.state_change_count();
  window->SetFullscreen(false, display::kInvalidDisplayId);
  window->SetFullscreen(true, display::kInvalidDisplayId);

  // A delayed _NET_WM_STATE update clearing _NET_WM_STATE_FULLSCREEN from the
  // prior SetFullscreen(false) must not exit the new fullscreen request or
  // clear restored bounds.
  window->UpdateWindowProperties({});
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);
  EXPECT_EQ(delegate.state_change_count(), state_changes_before);
  EXPECT_EQ(window->GetRestoredBoundsInDIP(), bounds);

  // After the WM processes both requests, the window remains fullscreen.
  sync_with_wm();
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kFullScreen);
  EXPECT_EQ(delegate.state_change_count(), state_changes_before);
  EXPECT_EQ(window->GetRestoredBoundsInDIP(), bounds);

  // Subsequent external WM fullscreen exit still propagates to the delegate.
  {
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_FULLSCREEN", false);
    ui::SendClientMessage(
        x11_window, ui::GetX11RootWindow(),
        connection->GetAtom("_NET_WM_STATE"),
        {0,
         static_cast<uint32_t>(connection->GetAtom("_NET_WM_STATE_FULLSCREEN")),
         0, 1, 0});
    waiter.Wait();
    sync_with_wm();
  }
  EXPECT_EQ(window->GetPlatformWindowState(), PlatformWindowState::kNormal);
  EXPECT_EQ(delegate.state(), PlatformWindowState::kNormal);
  EXPECT_EQ(delegate.state_change_count(), state_changes_before + 1);

  delegate.set_window(nullptr);
}

// TODO(crbug.com/40820331): Flaky on both Linux and ChromeOS.
// Tests that the minimization information is propagated to the
// PlatformWindowDelegate.
TEST_F(X11WindowTest,
       DISABLED_ToggleMinimizePropogateToPlatformWindowDelegate) {
  TestPlatformWindowDelegate delegate;
  constexpr gfx::Rect bounds(10, 10, 100, 100);
  auto window = CreateX11Window(&delegate, bounds, nullptr);
  delegate.set_window(window.get());
  window->Show(false);
  window->Activate();

  x11::Connection::Get()->DispatchAll();

  x11::Window x11_window = window->window();

  // Minimize by iconifying.
  {
    EXPECT_FALSE(window->IsMinimized());

    SendClientMessage(x11_window, GetX11RootWindow(),
                      x11::Connection::Get()->GetAtom("WM_CHANGE_STATE"),
                      {x11::WM_STATE_ICONIC, 0, 0, 0, 0});
    // Wait till set.
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_HIDDEN", true);
    waiter.Wait();
  }
  EXPECT_TRUE(window->IsMinimized());
  EXPECT_EQ(delegate.state(), PlatformWindowState::kMinimized);

  // Show from minimized by sending WM_STATE_NORMAL.
  {
    SendClientMessage(x11_window, GetX11RootWindow(),
                      x11::Connection::Get()->GetAtom("WM_CHANGE_STATE"),
                      {x11::WM_STATE_NORMAL, 0, 0, 0, 0});
    // Wait till unset.
    WMStateWaiter waiter(x11_window, "_NET_WM_STATE_HIDDEN", false);
    waiter.Wait();
  }
  EXPECT_FALSE(window->IsMinimized());
  EXPECT_EQ(delegate.state(), PlatformWindowState::kNormal);
}

// Tests that synchronous destruction of the window during event dispatching
// does not cause a UAF.
TEST_F(X11WindowTest, SynchronousDestructionDuringEventDispatch) {
  auto delegate = std::make_unique<DestructionWindowDelegate>();
  constexpr gfx::Rect bounds(10, 10, 100, 100);
  auto window = CreateX11Window(delegate.get(), bounds, nullptr);
  X11Window* window_ptr = window.get();
  delegate->set_window(std::move(window));

  // Create a CrossingEvent (EnterNotify) that will trigger OnActivationChanged.
  x11::CrossingEvent enter_event;
  enter_event.opcode = x11::CrossingEvent::EnterNotify;
  enter_event.event = static_cast<x11::Window>(delegate->widget());
  enter_event.root = x11::Connection::Get()->default_root();
  enter_event.same_screen_focus = 1;  // CROSSING_FLAG_FOCUS
  enter_event.mode = x11::NotifyMode::Normal;
  enter_event.detail = x11::NotifyDetail::Ancestor;

  x11::Event xev(false, std::move(enter_event));

  MouseEvent mouse_event(ui::EventType::kMouseEntered, gfx::Point(),
                         gfx::Point(), base::TimeTicks(), 0, 0);

  // This should trigger HandleEvent, which triggers OnCrossingEvent,
  // which triggers AfterActivationStateChanged, which triggers
  // OnActivationChanged(true), which destroys the window.
  // DispatchUiEvent will then continue and should return safely due to the
  // liveness check.
  window_ptr->DispatchUiEvent(&mouse_event, xev);
}

class X11WindowSyncCounterTest : public X11WindowTest {
 protected:
  void SetUp() override {
    X11WindowTest::SetUp();
    window_ = CreateX11Window(&delegate_, gfx::Rect(10, 10, 100, 100), nullptr);
    delegate_.set_window(window_.get());
    auto* connection = x11::Connection::Get();
    uint32_t counter = 0;
    if (connection->GetPropertyAs(
            xwindow(), connection->GetAtom("_NET_WM_SYNC_REQUEST_COUNTER"),
            &counter)) {
      counter_ = static_cast<x11::Sync::Counter>(counter);
    }
  }

  void TearDown() override {
    delegate_.set_window(nullptr);
    window_.reset();
    X11WindowTest::TearDown();
  }

  void SendSyncRequest(uint32_t value) {
    auto* connection = x11::Connection::Get();
    x11::ClientMessageEvent event{
        .format = 32,
        .window = xwindow(),
        .type = connection->GetAtom("WM_PROTOCOLS"),
    };
    event.data.data32 = {
        static_cast<uint32_t>(connection->GetAtom("_NET_WM_SYNC_REQUEST")), 0,
        value, 0, 0};
    connection->DispatchEvent(x11::Event(false, std::move(event)));
  }

  void SendConfigure(const gfx::Size& size) {
    x11::ConfigureNotifyEvent event{
        .event = xwindow(),
        .window = xwindow(),
        .width = static_cast<uint16_t>(size.width()),
        .height = static_cast<uint16_t>(size.height()),
    };
    x11::Connection::Get()->DispatchEvent(x11::Event(false, std::move(event)));
  }

  uint32_t GetCounterValue() {
    auto reply = x11::Connection::Get()->sync().QueryCounter(counter_).Sync();
    EXPECT_TRUE(reply);
    return reply ? reply->counter_value.lo : 0;
  }

  x11::Window xwindow() const {
    return static_cast<x11::Window>(delegate_.widget());
  }

  TestPlatformWindowDelegate delegate_;
  std::unique_ptr<X11Window> window_;
  x11::Sync::Counter counter_{};
};

// Tests that the sync counter is updated once a frame of the most recent
// configured size is swapped when the WM sends several ConfigureNotify events
// for a single _NET_WM_SYNC_REQUEST. Regression test for
// https://crbug.com/504189540.
TEST_F(X11WindowSyncCounterTest, MultipleConfiguresForOneSyncRequest) {
  if (counter_ == x11::Sync::Counter{}) {
    GTEST_SKIP() << "XSync is unavailable";
  }
  EXPECT_EQ(GetCounterValue(), 0u);

  SendSyncRequest(1);
  SendConfigure(gfx::Size(100, 100));
  SendConfigure(gfx::Size(101, 101));

  // A frame of the stale size must not update the counter.
  window_->OnCompleteSwapAfterResize(gfx::Size(100, 100));
  EXPECT_EQ(GetCounterValue(), 0u);

  window_->OnCompleteSwapAfterResize(gfx::Size(101, 101));
  EXPECT_EQ(GetCounterValue(), 1u);
}

// Tests that a new _NET_WM_SYNC_REQUEST discards the configured size from an
// earlier request that was never acknowledged.
TEST_F(X11WindowSyncCounterTest, NewSyncRequestResetsConfigureSize) {
  if (counter_ == x11::Sync::Counter{}) {
    GTEST_SKIP() << "XSync is unavailable";
  }

  SendSyncRequest(1);
  SendConfigure(gfx::Size(120, 120));

  // The counter must not be updated before the ConfigureNotify that follows
  // the new request has been handled.
  SendSyncRequest(2);
  window_->OnCompleteSwapAfterResize(gfx::Size(120, 120));
  EXPECT_EQ(GetCounterValue(), 0u);

  SendConfigure(gfx::Size(130, 130));
  window_->OnCompleteSwapAfterResize(gfx::Size(130, 130));
  EXPECT_EQ(GetCounterValue(), 2u);
}

// Under PointerRoot focus, a window that has the pointer stays active while
// one of its menus grabs the pointer. https://crbug.com/40134309
TEST_F(X11WindowTest, PointerFocusSurvivesPointerGrab) {
  ActivationTrackingWindowDelegate delegate;
  constexpr gfx::Rect bounds(10, 10, 100, 100);
  auto window = CreateX11Window(&delegate, bounds, nullptr);
  delegate.set_window(window.get());
  const auto x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  // The pointer enters the window while the PointerRoot is focused.
  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Ancestor);
  EXPECT_TRUE(delegate.active());

  // Another window (e.g. a menu) grabs the pointer.  The pointer does not move,
  // so the window still receives keyboard input and stays active.
  DispatchCrossingEvent(x11_window, false, x11::NotifyMode::Grab,
                        x11::NotifyDetail::Nonlinear);
  EXPECT_TRUE(delegate.active());

  // The grab ends with the pointer still in the window.
  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Ungrab,
                        x11::NotifyDetail::Nonlinear);
  EXPECT_TRUE(delegate.active());

  // The pointer leaves the window, so the PointerRoot no longer focuses it.
  DispatchCrossingEvent(x11_window, false, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Ancestor);
  EXPECT_FALSE(delegate.active());

  // A grab ending with the pointer outside the window leaves it inactive.
  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Ancestor);
  EXPECT_TRUE(delegate.active());
  DispatchCrossingEvent(x11_window, false, x11::NotifyMode::Grab,
                        x11::NotifyDetail::Nonlinear);
  EXPECT_TRUE(delegate.active());
  DispatchCrossingEvent(x11_window, false, x11::NotifyMode::Ungrab,
                        x11::NotifyDetail::Nonlinear);
  EXPECT_FALSE(delegate.active());

  delegate.set_window(nullptr);
}

// Under PointerRoot focus, a window stays active while the pointer moves into
// a window that has capture, e.g. its menu, and the activation change is
// applied when capture is released. https://crbug.com/40134309
TEST_F(X11WindowTest, PointerFocusDeferredWhileCaptured) {
  ActivationTrackingWindowDelegate delegate;
  auto window =
      CreateX11Window(&delegate, gfx::Rect(10, 10, 100, 100), nullptr);
  delegate.set_window(window.get());
  const auto x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  TestPlatformWindowDelegate menu_delegate;
  auto menu =
      CreateX11Window(&menu_delegate, gfx::Rect(50, 50, 100, 100), nullptr);
  menu_delegate.set_window(menu.get());

  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Ancestor);
  EXPECT_TRUE(delegate.active());

  // The pointer moves into the menu, which has capture.
  menu->SetCapture();
  DispatchCrossingEvent(x11_window, false, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Nonlinear);
  EXPECT_TRUE(delegate.active());

  // Capture is released with the pointer outside the window.
  menu->ReleaseCapture();
  RunPendingTasks();
  EXPECT_FALSE(delegate.active());

  // The pointer moves into the menu and back before capture is released.
  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Ancestor);
  EXPECT_TRUE(delegate.active());
  menu->SetCapture();
  DispatchCrossingEvent(x11_window, false, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Nonlinear);
  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Nonlinear);
  EXPECT_TRUE(delegate.active());
  menu->ReleaseCapture();
  RunPendingTasks();
  EXPECT_TRUE(delegate.active());

  menu_delegate.set_window(nullptr);
  delegate.set_window(nullptr);
}

// Activating an override-redirect window gives it input focus directly with
// SetInputFocus and marks it active right away. Any other window must then be
// deactivated right away too, instead of when its FocusOut event is processed
// later, which may be after the override-redirect window was closed.
// https://crbug.com/372283580
// Not on ChromeOS: there, windows are only override-redirect when
// UseTestConfigForPlatformWindows() is set, so the bubble would be managed.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(X11WindowTest, ActivatingOverrideRedirectWindowDeactivatesOthers) {
  ActivationTrackingWindowDelegate delegate;
  auto window =
      CreateX11Window(&delegate, gfx::Rect(10, 10, 100, 100), nullptr);
  delegate.set_window(window.get());
  const auto x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  ActivationTrackingWindowDelegate bubble_delegate;
  PlatformWindowInitProperties bubble_params(gfx::Rect(50, 50, 100, 100));
  bubble_params.type = PlatformWindowType::kBubble;
  auto bubble = std::make_unique<X11Window>(&bubble_delegate);
  bubble->Initialize(std::move(bubble_params));
  bubble_delegate.set_window(bubble.get());

  auto dispatch_focus_event = [](x11::Window target, bool focus_in) {
    x11::FocusEvent focus_event;
    focus_event.opcode = focus_in ? x11::FocusEvent::In : x11::FocusEvent::Out;
    focus_event.event = target;
    focus_event.mode = x11::NotifyMode::Normal;
    focus_event.detail = x11::NotifyDetail::Nonlinear;
    x11::Connection::Get()->DispatchEvent(
        x11::Event(false, std::move(focus_event)));
  };

  // The window manager focuses the main window.
  dispatch_focus_event(x11_window, true);
  EXPECT_TRUE(delegate.active());

  bubble->Show(false);
  bubble->Activate();
  EXPECT_TRUE(bubble_delegate.active());
  EXPECT_FALSE(delegate.active());

  // The FocusOut that the X server sends for the main window must not change
  // anything.
  dispatch_focus_event(x11_window, false);
  EXPECT_FALSE(delegate.active());
  EXPECT_TRUE(bubble_delegate.active());

  // When the bubble is closed, focus returns to the main window.
  bubble_delegate.set_window(nullptr);
  bubble.reset();
  dispatch_focus_event(x11_window, true);
  EXPECT_TRUE(delegate.active());

  delegate.set_window(nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Activating a window that the X server cannot focus (e.g. because the window
// manager unmapped it) must not mark it active.
TEST_F(X11WindowTest, ActivateUnviewableWindowDoesNotActivate) {
  ActivationTrackingWindowDelegate delegate;
  PlatformWindowInitProperties init_params(gfx::Rect(10, 10, 100, 100));
  init_params.type = PlatformWindowType::kBubble;
  auto window = std::make_unique<X11Window>(&delegate);
  window->Initialize(std::move(init_params));
  delegate.set_window(window.get());
  const auto x11_window = static_cast<x11::Window>(delegate.widget());

  window->Show(false);
  x11::Connection::Get()->UnmapWindow({x11_window}).Sync();
  window->Activate();
  EXPECT_FALSE(delegate.active());
  EXPECT_FALSE(window->IsActive());

  delegate.set_window(nullptr);
}

// Unmapping a window must report the loss of activation and capture to the
// delegate.
TEST_F(X11WindowTest, UnmapNotifyDeactivatesAndReleasesCapture) {
  ActivationTrackingWindowDelegate delegate;
  auto window =
      CreateX11Window(&delegate, gfx::Rect(10, 10, 100, 100), nullptr);
  delegate.set_window(window.get());
  const auto x11_window = static_cast<x11::Window>(delegate.widget());
  ASSERT_NE(x11_window, x11::Window::None);

  // The pointer enters the window while the PointerRoot is focused, then the
  // window grabs the pointer.
  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Normal,
                        x11::NotifyDetail::Ancestor);
  DispatchCrossingEvent(x11_window, true, x11::NotifyMode::Grab,
                        x11::NotifyDetail::Nonlinear);
  ASSERT_TRUE(delegate.active());
  ASSERT_EQ(delegate.lost_capture_count(), 0);

  x11::UnmapNotifyEvent unmap_event;
  unmap_event.event = x11_window;
  unmap_event.window = x11_window;
  x11::Connection::Get()->DispatchEvent(
      x11::Event(false, std::move(unmap_event)));
  EXPECT_FALSE(delegate.active());
  EXPECT_FALSE(window->IsActive());
  EXPECT_EQ(delegate.lost_capture_count(), 1);

  delegate.set_window(nullptr);
}

// A window restored to a workspace other than the current one must not be
// activated, since that makes some window managers (e.g. xfwm4) move it to
// the current workspace. https://crbug.com/41454453
TEST_F(X11WindowTest, ShowOnOtherWorkspaceDoesNotActivate) {
  auto* connection = x11::Connection::Get();
  int32_t current_desktop = 0;
  if (!GetCurrentDesktop(&current_desktop)) {
    GTEST_SKIP() << "Requires a window manager with workspaces.";
  }
  const int32_t other_desktop = current_desktop == 0 ? 1 : 0;

  TestPlatformWindowDelegate delegate;
  PlatformWindowInitProperties init_params(gfx::Rect(10, 10, 100, 100));
  init_params.workspace = base::NumberToString(other_desktop);
  auto window = std::make_unique<X11Window>(&delegate);
  delegate.set_window(window.get());
  window->Initialize(std::move(init_params));
  const auto x11_window = static_cast<x11::Window>(delegate.widget());

  window->Show(/*inactive=*/false);
  window->Activate();
  {
    base::RunLoop run_loop;
    x11::WmSync wm_sync(connection, run_loop.QuitClosure());
    run_loop.Run();
  }

  uint32_t user_time = 1;
  EXPECT_TRUE(connection->GetPropertyAs(
      x11_window, connection->GetAtom("_NET_WM_USER_TIME"), &user_time));
  EXPECT_EQ(user_time, 0u);
  int32_t desktop = -1;
  EXPECT_TRUE(GetCurrentDesktop(&desktop));
  EXPECT_EQ(desktop, current_desktop);
  std::vector<x11::Atom> wm_state;
  connection->GetArrayProperty(x11_window, connection->GetAtom("_NET_WM_STATE"),
                               &wm_state);
  EXPECT_FALSE(std::ranges::contains(
      wm_state, connection->GetAtom("_NET_WM_STATE_DEMANDS_ATTENTION")));

  delegate.set_window(nullptr);
}

#if !BUILDFLAG(IS_CHROMEOS)
// A bubble with a managed parent window must be WM-managed with
// WM_TRANSIENT_FOR instead of override_redirect so it does not float above
// unrelated windows, while a bubble anchored to an override-redirect parent
// (such as a menu) stays override_redirect. https://crbug.com/394644375
// Guarded to !IS_CHROMEOS because ChromeOS X11Window unconditionally overrides
// override_redirect based on UseTestConfigForPlatformWindows().
TEST_F(X11WindowTest, BubbleWithManagedParentUsesTransientFor) {
  auto* connection = x11::Connection::Get();

  TestPlatformWindowDelegate parent_delegate;
  auto parent =
      CreateX11Window(&parent_delegate, gfx::Rect(10, 10, 200, 200), nullptr);
  const auto parent_xwindow =
      static_cast<x11::Window>(parent_delegate.widget());

  TestPlatformWindowDelegate bubble_delegate;
  PlatformWindowInitProperties bubble_params(gfx::Rect(50, 50, 100, 80));
  bubble_params.type = PlatformWindowType::kBubble;
  bubble_params.parent_widget = parent_delegate.widget();
  auto bubble = std::make_unique<X11Window>(&bubble_delegate);
  bubble_delegate.set_window(bubble.get());
  bubble->Initialize(std::move(bubble_params));
  const auto bubble_xwindow =
      static_cast<x11::Window>(bubble_delegate.widget());

  auto bubble_attrs = connection->GetWindowAttributes({bubble_xwindow}).Sync();
  ASSERT_TRUE(bubble_attrs);
  EXPECT_FALSE(bubble_attrs->override_redirect);

  x11::Window transient_for = x11::Window::None;
  EXPECT_TRUE(connection->GetPropertyAs(
      bubble_xwindow, x11::Atom::WM_TRANSIENT_FOR, &transient_for));
  EXPECT_EQ(transient_for, parent_xwindow);

  x11::Atom window_type = x11::Atom::None;
  EXPECT_TRUE(connection->GetPropertyAs(
      bubble_xwindow, connection->GetAtom("_NET_WM_WINDOW_TYPE"),
      &window_type));
  EXPECT_EQ(window_type, connection->GetAtom("_NET_WM_WINDOW_TYPE_UTILITY"));

  // A bubble anchored to an override-redirect parent (e.g. a menu) must remain
  // override_redirect so it can stack above that parent.
  TestPlatformWindowDelegate menu_delegate;
  PlatformWindowInitProperties menu_params(gfx::Rect(20, 20, 100, 100));
  menu_params.type = PlatformWindowType::kMenu;
  auto menu = std::make_unique<X11Window>(&menu_delegate);
  menu_delegate.set_window(menu.get());
  menu->Initialize(std::move(menu_params));

  TestPlatformWindowDelegate menu_bubble_delegate;
  PlatformWindowInitProperties menu_bubble_params(gfx::Rect(60, 60, 100, 80));
  menu_bubble_params.type = PlatformWindowType::kBubble;
  menu_bubble_params.parent_widget = menu_delegate.widget();
  auto menu_bubble = std::make_unique<X11Window>(&menu_bubble_delegate);
  menu_bubble_delegate.set_window(menu_bubble.get());
  menu_bubble->Initialize(std::move(menu_bubble_params));
  const auto menu_bubble_xwindow =
      static_cast<x11::Window>(menu_bubble_delegate.widget());

  auto menu_bubble_attrs =
      connection->GetWindowAttributes({menu_bubble_xwindow}).Sync();
  ASSERT_TRUE(menu_bubble_attrs);
  EXPECT_TRUE(menu_bubble_attrs->override_redirect);

  x11::Window menu_transient_for = x11::Window::None;
  EXPECT_FALSE(connection->GetPropertyAs(
      menu_bubble_xwindow, x11::Atom::WM_TRANSIENT_FOR, &menu_transient_for));

  x11::Atom menu_bubble_type = x11::Atom::None;
  EXPECT_TRUE(connection->GetPropertyAs(
      menu_bubble_xwindow, connection->GetAtom("_NET_WM_WINDOW_TYPE"),
      &menu_bubble_type));
  EXPECT_EQ(menu_bubble_type,
            connection->GetAtom("_NET_WM_WINDOW_TYPE_NOTIFICATION"));

  menu_bubble_delegate.set_window(nullptr);
  menu_delegate.set_window(nullptr);
  bubble_delegate.set_window(nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Windows created after the X connection breaks must not be registered: every
// XID generated on a broken connection is the same invalid value.
TEST_F(X11WindowTest, InitializeOnBrokenConnection) {
  base::Thread thread("BrokenX11Connection");
  ASSERT_TRUE(thread.StartWithOptions(
      base::Thread::Options(base::MessagePumpType::UI, 0)));
  base::RunLoop run_loop;
  thread.task_runner()->PostTaskAndReply(
      FROM_HERE, base::BindOnce([] {
        // The connection and event source are per-thread, so breaking this
        // connection leaves the fixture's one usable.
        auto* connection = x11::Connection::Get();
        ASSERT_TRUE(connection->Ready());
        // Start watching the fd while it's valid, as in production.
        X11EventSource event_source(connection);
        shutdown(connection->GetFd(), SHUT_RD);
        connection->GetInputFocus().Sync();
        ASSERT_FALSE(connection->Ready());

        TestPlatformWindowDelegate delegate1;
        TestPlatformWindowDelegate delegate2;
        X11Window window1(&delegate1);
        window1.Initialize(PlatformWindowInitProperties(gfx::Rect(100, 100)));
        X11Window window2(&delegate2);
        window2.Initialize(PlatformWindowInitProperties(gfx::Rect(100, 100)));
        EXPECT_EQ(window1.GetWidget(), gfx::kNullAcceleratedWidget);
        EXPECT_EQ(window2.GetWidget(), gfx::kNullAcceleratedWidget);
      }),
      run_loop.QuitClosure());
  run_loop.Run();
}

}  // namespace ui
