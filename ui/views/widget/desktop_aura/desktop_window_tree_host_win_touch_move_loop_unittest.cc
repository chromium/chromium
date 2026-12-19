// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <windows.h>

#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/cancelable_callback.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/stack_allocated.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_observer.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/ui_base_types.h"
#include "ui/events/event.h"
#include "ui/events/event_handler.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/types/event_type.h"
#include "ui/views/test/desktop_window_tree_host_win_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_win.h"
#include "ui/views/widget/widget.h"
#include "ui/views/win/hwnd_message_handler.h"
#include "ui/views/win/touch_move_loop_promoter.h"
#include "ui/views/win/touch_move_loop_test_util.h"

namespace views::test {
namespace {

constexpr UINT32 kPrimaryId = 42;
constexpr UINT32 kOtherId = 43;
constexpr char kPromotionOutcomeHistogram[] =
    "Views.Win.TouchMoveLoop.PromotionOutcome";
constexpr char kMoveLoopResultHistogram[] = "Views.Win.TouchMoveLoop.Result";

// Subclasses `hwnd` to swallow `WM_SYSCOMMAND` and observe message delivery;
// detaches on `WM_NCDESTROY` or destruction. Assumes it remains the outermost
// `GWLP_WNDPROC` subclass while active.
class ScopedSysCommandInterceptor {
 public:
  explicit ScopedSysCommandInterceptor(HWND hwnd) : hwnd_(hwnd) {
    CHECK(!::GetPropW(hwnd_, kPropName));
    CHECK(::SetPropW(hwnd_, kPropName, this));
    orig_ = SetProc(hwnd_, &WndProc);
    CHECK(orig_);
  }

  ScopedSysCommandInterceptor(const ScopedSysCommandInterceptor&) = delete;
  ScopedSysCommandInterceptor& operator=(const ScopedSysCommandInterceptor&) =
      delete;

  ~ScopedSysCommandInterceptor() {
    if (orig_ && ::IsWindow(hwnd_)) {
      CHECK_EQ(::GetWindowLongPtr(hwnd_, GWLP_WNDPROC),
               reinterpret_cast<LONG_PTR>(&WndProc));
      SetProc(hwnd_, orig_);
      ::RemovePropW(hwnd_, kPropName);
    }
  }

  int count() const { return count_; }
  WPARAM last_w_param() const { return last_w_param_; }
  LPARAM last_l_param() const { return last_l_param_; }

  void set_on_sys_command(base::RepeatingClosure callback) {
    on_sys_command_ = std::move(callback);
  }

 private:
  static constexpr wchar_t kPropName[] = L"ViewsScopedSysCommandInterceptor";

  static WNDPROC SetProc(HWND hwnd, WNDPROC proc) {
    return reinterpret_cast<WNDPROC>(::SetWindowLongPtr(
        hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(proc)));
  }

  static LRESULT CALLBACK WndProc(HWND hwnd,
                                  UINT message,
                                  WPARAM w_param,
                                  LPARAM l_param) {
    auto* inst =
        static_cast<ScopedSysCommandInterceptor*>(::GetPropW(hwnd, kPropName));
    WNDPROC orig = inst ? inst->orig_ : nullptr;
    if (!orig) {
      return ::DefWindowProc(hwnd, message, w_param, l_param);
    }
    if (message == WM_SYSCOMMAND) {
      ++inst->count_;
      inst->last_w_param_ = w_param;
      inst->last_l_param_ = l_param;
      if (inst->on_sys_command_) {
        base::RepeatingClosure callback = inst->on_sys_command_;
        callback.Run();
      }
      return 0;
    }
    if (message == WM_NCDESTROY) {
      CHECK_EQ(::GetWindowLongPtr(hwnd, GWLP_WNDPROC),
               reinterpret_cast<LONG_PTR>(&WndProc));
      SetProc(hwnd, orig);
      ::RemovePropW(hwnd, kPropName);
      inst->orig_ = nullptr;
    }
    return ::CallWindowProc(orig, hwnd, message, w_param, l_param);
  }

  const HWND hwnd_;
  WNDPROC orig_ = nullptr;
  int count_ = 0;
  WPARAM last_w_param_ = 0;
  LPARAM last_l_param_ = 0;
  base::RepeatingClosure on_sys_command_;
};

// RAII pre-target `ui::EventHandler` forwarding all events to a single
// callback.
class ScopedPreTargetHandler : public ui::EventHandler,
                               public aura::WindowObserver {
 public:
  ScopedPreTargetHandler(Widget* widget,
                         base::RepeatingCallback<void(ui::Event*)> on_event)
      : on_event_(std::move(on_event)) {
    CHECK(widget);
    aura::Window* native_window = widget->GetNativeWindow();
    CHECK(native_window);
    aura::Window* root_window = native_window->GetRootWindow();
    CHECK(root_window);
    root_window_observation_.Observe(root_window);
    root_window->AddPreTargetHandler(this);
  }

  ScopedPreTargetHandler(const ScopedPreTargetHandler&) = delete;
  ScopedPreTargetHandler& operator=(const ScopedPreTargetHandler&) = delete;

  ~ScopedPreTargetHandler() override { Detach(); }

  // ui::EventHandler:
  void OnEvent(ui::Event* event) override { on_event_.Run(event); }

  // aura::WindowObserver:
  void OnWindowDestroying(aura::Window* window) override {
    CHECK_EQ(root_window_observation_.GetSource(), window);
    Detach();
  }

 private:
  void Detach() {
    if (!root_window_observation_.IsObserving()) {
      return;
    }
    root_window_observation_.GetSource()->RemovePreTargetHandler(this);
    root_window_observation_.Reset();
  }

  base::ScopedObservation<aura::Window, aura::WindowObserver>
      root_window_observation_{this};
  base::RepeatingCallback<void(ui::Event*)> on_event_;
};

struct TestWindow {
  std::unique_ptr<Widget> widget;
  HWND hwnd = nullptr;
  // Declared after `widget` so reverse destruction unsubclasses `hwnd` before
  // destroying `widget`.
  std::unique_ptr<ScopedSysCommandInterceptor> sys;

  bool Post(UINT message, WPARAM w_param = 0, LPARAM l_param = 0) const {
    return ::PostMessage(hwnd, message, w_param, l_param) != FALSE;
  }

  Widget::MoveLoopResult RunMove(
      Widget::MoveLoopSource source = Widget::MoveLoopSource::kTouch) const {
    return widget->RunMoveLoop({}, source,
                               Widget::MoveLoopEscapeBehavior::kDontHide);
  }

  DesktopWindowTreeHostWinTestApi Api() const {
    return DesktopWindowTreeHostWinTestApi(
        static_cast<DesktopWindowTreeHostWin*>(
            widget->GetNativeWindow()->GetHost()));
  }

  bool Touch(UINT message,
             POINTER_FLAGS flags,
             POINT client_pt = {90, 90},
             UINT32 pointer_id = kPrimaryId,
             HWND target_hwnd = nullptr) const {
    POINT screen_pt = client_pt;
    ::ClientToScreen(hwnd, &screen_pt);
    POINTER_TOUCH_INFO info = {};
    info.pointerInfo = {.pointerType = PT_TOUCH,
                        .pointerId = pointer_id,
                        .pointerFlags = flags,
                        .hwndTarget = target_hwnd ? target_hwnd : hwnd,
                        .ptPixelLocation = screen_pt,
                        .ptPixelLocationRaw = screen_pt};
    return Api().SimulateTouchEventForTesting(
        message, pointer_id, MAKELPARAM(screen_pt.x, screen_pt.y), info);
  }

  void Pen(UINT message,
           POINTER_FLAGS flags,
           POINT client_pt = {90, 90},
           UINT32 pointer_id = kOtherId) const {
    POINT screen_pt = client_pt;
    ::ClientToScreen(hwnd, &screen_pt);
    POINTER_PEN_INFO info = {};
    info.pointerInfo = {.pointerType = PT_PEN,
                        .pointerId = pointer_id,
                        .pointerFlags = flags,
                        .hwndTarget = hwnd,
                        .ptPixelLocation = screen_pt,
                        .ptPixelLocationRaw = screen_pt};
    Api().SimulatePenEventForTesting(message, pointer_id, info);
  }
};

struct PostedMessage {
  UINT message;
  WPARAM w_param = 0;
  LPARAM l_param = 0;
};

struct MoveOptions {
  STACK_ALLOCATED();

 public:
  Widget::MoveLoopSource mode = Widget::MoveLoopSource::kTouch;
  bool send_up = true;
  bool* out_update_handled = nullptr;
};

// Holds `ScopedFeatureList` in a base class constructed before
// `DesktopWidgetTest` (`ViewsTestBase`'s `TaskEnvironment`) so
// `~ScopedFeatureList()` runs after `~TaskEnvironment()` joins GPU threads.
class ScopedFeatureListMixin {
 protected:
  explicit ScopedFeatureListMixin(
      const std::vector<base::test::FeatureRef>& disabled_features) {
    feature_list_.InitWithFeatures({}, disabled_features);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class HWNDMessageHandlerTouchMoveLoopTest : private ScopedFeatureListMixin,
                                            public DesktopWidgetTest {
 public:
  // Keep touch presses dispatched to Aura from calling `::SetCursorPos()` and
  // moving the system cursor.
  HWNDMessageHandlerTouchMoveLoopTest()
      : ScopedFeatureListMixin({features::kEnableTouchDragCursorSync}) {}

  void TearDown() override {
    DesktopWidgetTest::TearDown();
    while (PopMsg(WM_QUIT)) {
    }
  }

 protected:
  using Outcome = TouchMousePromotionOutcome;

  static POINTER_FLAGS TouchContactFlags() {
    return POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT |
           POINTER_FLAG_FIRSTBUTTON | POINTER_FLAG_PRIMARY;
  }

  static POINTER_FLAGS SecondaryTouchContactFlags() {
    return POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT |
           POINTER_FLAG_FIRSTBUTTON;
  }

  static WORD CanceledPointerMessageFlags() {
    return POINTER_MESSAGE_FLAG_INRANGE | POINTER_MESSAGE_FLAG_INCONTACT |
           POINTER_MESSAGE_FLAG_PRIMARY | POINTER_MESSAGE_FLAG_CANCELED;
  }

  static void ExpectScMove(WPARAM w_param) {
    // `SC_MOVE | 0x0002` is the `SC_DRAGMOVE` `wParam` sent by
    // `HWNDMessageHandler::RunMoveLoop()`.
    EXPECT_EQ(static_cast<WPARAM>(SC_MOVE | 0x0002), w_param);
  }

  static void ExpectMoveLoopUma(const base::HistogramTester& histograms,
                                Outcome outcome,
                                bool move_result = false) {
    histograms.ExpectUniqueSample(kPromotionOutcomeHistogram, outcome, 1);
    histograms.ExpectUniqueSample(kMoveLoopResultHistogram, move_result, 1);
  }

  static void ExpectScMoveResult(const TestWindow& win,
                                 const base::HistogramTester& histograms,
                                 Outcome outcome,
                                 bool move_result = false) {
    EXPECT_EQ(1, win.sys->count());
    ExpectScMove(win.sys->last_w_param());
    ExpectMoveLoopUma(histograms, outcome, move_result);
  }

  static void ExpectRejectedPreservingCapture(
      const TestWindow& win,
      Widget::MoveLoopSource source = Widget::MoveLoopSource::kTouch,
      base::HistogramTester* histograms = nullptr) {
    aura::Window* window = win.widget->GetNativeWindow();
    aura::WindowEventDispatcher* dispatcher = window->GetHost()->dispatcher();
    ui::test::EventGenerator generator(window->GetRootWindow());
    generator.MoveMouseTo(window->GetBoundsInScreen().CenterPoint());
    generator.PressLeftButton();
    ASSERT_TRUE(dispatcher->mouse_pressed_handler());

    ::SetCapture(win.hwnd);
    const bool had_capture = (::GetCapture() == win.hwnd);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, win.RunMove(source));
    if (had_capture) {
      EXPECT_EQ(win.hwnd, ::GetCapture());
      if (::GetCapture() == win.hwnd) {
        ::ReleaseCapture();
      }
    }
    EXPECT_TRUE(dispatcher->mouse_pressed_handler());
    generator.ReleaseLeftButton();
    EXPECT_EQ(0, win.sys->count());
    if (histograms && source == Widget::MoveLoopSource::kTouch) {
      ExpectMoveLoopUma(*histograms, Outcome::kAbortedCanceled);
    }
  }

  template <typename Fn>
  [[nodiscard]] static std::unique_ptr<base::CancelableOnceClosure> PostTask(
      Fn&& callback) {
    auto closure = std::make_unique<base::CancelableOnceClosure>(
        base::BindLambdaForTesting(std::forward<Fn>(callback)));
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, closure->callback());
    return closure;
  }

  template <typename Fn>
  static bool DispatchTouch(const TestWindow& win,
                            Fn callback,
                            bool send_up = true,
                            ui::EventType type = ui::EventType::kTouchMoved) {
    bool pressed = false;
    bool ran = false;
    ScopedPreTargetHandler handler(
        win.widget.get(),
        base::BindLambdaForTesting(
            [&pressed, &ran, type, &callback](ui::Event* event) {
              if (!event->IsTouchEvent()) {
                return;
              }
              if (event->type() == ui::EventType::kTouchPressed) {
                pressed = true;
              }
              if (!ran && event->type() == type) {
                ran = true;
                callback();
              }
            }));
    bool handled = win.Touch(WM_POINTERDOWN,
                             POINTER_FLAG_DOWN | TouchContactFlags(), {50, 50});
    if (type == ui::EventType::kTouchMoved) {
      EXPECT_TRUE(pressed);
      handled = win.Touch(WM_POINTERUPDATE,
                          POINTER_FLAG_UPDATE | TouchContactFlags());
    }
    if (send_up && win.widget && win.widget->GetNativeWindow()) {
      win.Touch(WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY);
    }
    EXPECT_TRUE(ran);
    return handled;
  }

  static Widget::MoveLoopResult RunTouchMove(
      const TestWindow& src,
      std::initializer_list<PostedMessage> posts = {},
      MoveOptions options = {}) {
    Widget::MoveLoopResult result = Widget::MoveLoopResult::kCanceled;
    const bool handled = DispatchTouch(
        src,
        [&src, &posts, &options, &result]() {
          for (const PostedMessage& item : posts) {
            ASSERT_TRUE(src.Post(item.message, item.w_param, item.l_param));
          }
          result = src.RunMove(options.mode);
        },
        options.send_up);
    if (options.out_update_handled) {
      *options.out_update_handled = handled;
    }
    return result;
  }

  TestWindow CreateShownWindow(
      bool intercept = true,
      int x = 100,
      Widget::InitParams::Activatable activatable =
          Widget::InitParams::Activatable::kDefault,
      ui::ZOrderLevel z_order = ui::ZOrderLevel::kNormal) {
    auto widget = std::make_unique<Widget>();
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    params.bounds = {x, 100, 200, 200};
    params.activatable = activatable;
    params.z_order = z_order;
    widget->Init(std::move(params));
    widget->Show();
    WidgetVisibleWaiter(widget.get()).Wait();
    // Live desktop input processed during `Show()` can re-sync thread
    // `VK_LBUTTON` state before the test begins.
    lbutton_guard_.Set(false);
    HWND hwnd = widget->GetNativeWindow()->GetHost()->GetAcceleratedWidget();
    return {std::move(widget), hwnd,
            intercept ? std::make_unique<ScopedSysCommandInterceptor>(hwnd)
                      : nullptr};
  }

 private:
  ScopedThreadLeftButtonDown lbutton_guard_{/*down=*/false};
  base::AutoReset<bool> reset_pen_active_{
      DesktopWindowTreeHostWinTestApi::ResetPenActiveInClientAreaForTesting()};
};

}  // namespace
}  // namespace views::test
