// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <windows.h>

#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/cancelable_callback.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/stack_allocated.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_observer.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-shared.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/ui_base_types.h"
#include "ui/base/win/window_event_target.h"
#include "ui/events/event.h"
#include "ui/events/event_handler.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/test/desktop_window_tree_host_win_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/desktop_aura/desktop_drag_drop_client_win.h"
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

  void set_on_capture_changed(base::RepeatingClosure callback) {
    on_capture_changed_ = std::move(callback);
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
    if (message == WM_CAPTURECHANGED && inst->on_capture_changed_) {
      base::RepeatingClosure callback = inst->on_capture_changed_;
      callback.Run();
      if (!inst->orig_) {
        return 0;
      }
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
  base::RepeatingClosure on_capture_changed_;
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

  explicit HWNDMessageHandlerTouchMoveLoopTest(
      const std::vector<base::test::FeatureRef>& disabled_features)
      : ScopedFeatureListMixin(disabled_features) {}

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

  static void ExpectNotBlockedByCompetingLoop(const TestWindow& win,
                                              Widget::MoveLoopSource source) {
    base::HistogramTester histograms;
    aura::Window* window = win.widget->GetNativeWindow();
    aura::WindowEventDispatcher* dispatcher = window->GetHost()->dispatcher();
    ui::test::EventGenerator generator(window->GetRootWindow());
    generator.MoveMouseTo(window->GetBoundsInScreen().CenterPoint());
    generator.PressLeftButton();
    ASSERT_TRUE(dispatcher->mouse_pressed_handler());

    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, win.RunMove(source));
    EXPECT_FALSE(dispatcher->mouse_pressed_handler());
    if (source == Widget::MoveLoopSource::kTouch) {
      ExpectScMoveResult(win, histograms, Outcome::kNoActiveTouchPointer);
    } else {
      EXPECT_EQ(1, win.sys->count());
      ExpectScMove(win.sys->last_w_param());
      histograms.ExpectTotalCount(kPromotionOutcomeHistogram, 0);
      histograms.ExpectTotalCount(kMoveLoopResultHistogram, 0);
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

class HWNDMessageHandlerTouchMoveLoopPromotionDisabledTest
    : public HWNDMessageHandlerTouchMoveLoopTest {
 public:
  HWNDMessageHandlerTouchMoveLoopPromotionDisabledTest()
      : HWNDMessageHandlerTouchMoveLoopTest(
            {features::kEnableTouchDragCursorSync,
             features::kWaitForTouchMousePromotion}) {}
};

// Ineligible preconditions (no active touch, mouse move loop, `VK_LBUTTON`
// already down, handled `WM_POINTERDOWN`) skip promotion, and an
// already-closing window skips `SC_MOVE` and UMA altogether.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       SkipsPromotionWhenIneligibleOrClosing) {
  // No active touch contact.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    win.RunMove();
    ExpectScMoveResult(win, histograms, Outcome::kNoActiveTouchPointer);
  }

  // Mouse-sourced move loop during active touch does not promote or emit UMA.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    RunTouchMove(win, {}, {.mode = Widget::MoveLoopSource::kMouse});
    EXPECT_EQ(1, win.sys->count());
    histograms.ExpectTotalCount(kPromotionOutcomeHistogram, 0);
    histograms.ExpectTotalCount(kMoveLoopResultHistogram, 0);
  }

  // `VK_LBUTTON` already down skips promotion and leaves the triggering update
  // unhandled.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    const bool update_handled = DispatchTouch(win, [&win]() {
      ScopedThreadLeftButtonDown lbutton_down(/*down=*/true);
      win.RunMove();
    });
    EXPECT_FALSE(update_handled);
    ExpectScMoveResult(win, histograms, Outcome::kAlreadyPromoted);
  }

  // Handled `WM_POINTERDOWN` skips `DefWindowProc()`, so no contact is tracked.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    ScopedPreTargetHandler consume_press(
        win.widget.get(), base::BindLambdaForTesting([](ui::Event* event) {
          if (event->type() == ui::EventType::kTouchPressed) {
            event->SetHandled();
          }
        }));
    EXPECT_TRUE(win.Touch(WM_POINTERDOWN,
                          POINTER_FLAG_DOWN | TouchContactFlags(), {50, 50}));
    win.RunMove();
    win.Touch(WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY);
    ExpectScMoveResult(win, histograms, Outcome::kNoActiveTouchPointer);
  }

  // Already-closing window returns `kCanceled` without `SC_MOVE` or UMA.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    WidgetDestroyedWaiter destroyed_waiter(win.widget.get());
    win.widget->Close();
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, win.RunMove());
    EXPECT_EQ(0, win.sys->count());
    histograms.ExpectTotalCount(kPromotionOutcomeHistogram, 0);
    histograms.ExpectTotalCount(kMoveLoopResultHistogram, 0);
    destroyed_waiter.Wait();
  }
}

// Destroying the window synchronously inside `::ReleaseCapture()` returns
// `kCanceled` without entering promotion, `SC_MOVE`, or emitting UMA.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       DestroyingWindowDuringReleaseCaptureReturnsCanceledWithoutUma) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  ::SetCapture(win.hwnd);
  ASSERT_EQ(win.hwnd, ::GetCapture());
  bool destroyed_in_capture_changed = false;
  win.sys->set_on_capture_changed(base::BindLambdaForTesting([&]() {
    if (!destroyed_in_capture_changed) {
      destroyed_in_capture_changed = true;
      win.widget->CloseNow();
    }
  }));
  const Widget::MoveLoopResult result =
      RunTouchMove(win, {}, {.send_up = false});
  EXPECT_TRUE(destroyed_in_capture_changed);
  EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
  EXPECT_EQ(0, win.sys->count());
  histograms.ExpectTotalCount(kPromotionOutcomeHistogram, 0);
  histograms.ExpectTotalCount(kMoveLoopResultHistogram, 0);
  TouchMoveLoopPromoter::GetForCurrentThread().OnPointerEnded(kPrimaryId);
}

// Kill switch disabled skips flushing the in-flight update and `PeekMessage()`
// promotion, leaving the triggering update unhandled and queued presses
// untouched.
TEST_F(HWNDMessageHandlerTouchMoveLoopPromotionDisabledTest,
       KillSwitchDisabledSkipsPromotionAndRecordsOutcome) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  bool update_handled = true;
  {
    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled,
              RunTouchMove(win, {{WM_LBUTTONDOWN, MK_LBUTTON}},
                           {.out_update_handled = &update_handled}));
  }
  EXPECT_FALSE(update_handled);
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
  ExpectScMoveResult(win, histograms, Outcome::kSkippedFeatureDisabled);
}

// Kill switch disabled leaves touch `RunMoveLoop()` unblocked by a competing
// native modal loop or ineligible target window state.
TEST_F(HWNDMessageHandlerTouchMoveLoopPromotionDisabledTest,
       CompetingModalLoopDoesNotBlockWhenKillSwitchDisabled) {
  TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
  TestWindow other = CreateShownWindow(/*intercept=*/false, 340);
  ::SendMessage(other.hwnd, WM_ENTERSIZEMOVE, 0, 0);
  ExpectNotBlockedByCompetingLoop(win, Widget::MoveLoopSource::kTouch);
  ::SendMessage(other.hwnd, WM_EXITSIZEMOVE, 0, 0);
}

TEST_F(HWNDMessageHandlerTouchMoveLoopPromotionDisabledTest,
       IneligibleWindowDoesNotBlockWhenKillSwitchDisabled) {
  for (int state = 0; state < 3; ++state) {
    SCOPED_TRACE(base::StringPrintf("state=%d", state));
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    const bool update_handled = DispatchTouch(
        win,
        [&]() {
          if (state == 0) {
            win.widget->SetFullscreen(true);
          } else if (state == 1) {
            ::EnableWindow(win.hwnd, FALSE);
          } else {
            ::ShowWindow(win.hwnd, SW_MINIMIZE);
            ASSERT_TRUE(::IsIconic(win.hwnd));
          }
          ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
          result = win.RunMove();
        },
        /*send_up=*/true, ui::EventType::kTouchMoved);

    EXPECT_FALSE(update_handled);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
    ExpectScMoveResult(win, histograms, Outcome::kSkippedFeatureDisabled);

    if (state == 0) {
      win.widget->SetFullscreen(false);
    } else if (state == 1) {
      ::EnableWindow(win.hwnd, TRUE);
    } else {
      ::ShowWindow(win.hwnd, SW_RESTORE);
    }
  }
}

// Flushing an in-flight `WM_POINTERUPDATE` or `WM_NCPOINTERUPDATE` forwards
// the full `WPARAM` to `DefWindowProc()`, suppresses `WM_MOUSEACTIVATE` during
// promotion, marks the triggering update handled on unwind, and consumes the
// queued touch-promoted press via non-blocking `PeekMessage()`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       FlushForwardsUpdateAndPromotesFromQueuedPress) {
  // Client `WM_POINTERUPDATE` forwards the full `WPARAM`, suppresses
  // `WM_MOUSEACTIVATE` while awaiting promotion, marks the update handled on
  // unwind, and consumes the queued press via non-blocking `PeekMessage()`.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    // Query `WM_MOUSEACTIVATE` on a separate window without an active
    // touch-down debounce context so suppression comes from
    // `TouchMoveLoopPromoter`.
    TestWindow other = CreateShownWindow(/*intercept=*/false, 340);
    int flush_calls = 0;
    HWND flushed_hwnd = nullptr;
    UINT flushed_message = 0;
    WPARAM flushed_w_param = 0;
    LRESULT mouse_activate_result = 0;
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&win, &other, &flush_calls, &flushed_hwnd, &flushed_message,
             &flushed_w_param, &mouse_activate_result](
                HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param) {
              ++flush_calls;
              flushed_hwnd = hwnd;
              flushed_message = message;
              flushed_w_param = w_param;
              mouse_activate_result =
                  ::SendMessage(other.hwnd, WM_MOUSEACTIVATE, 0,
                                MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));
              ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
            }));

    bool update_handled = false;
    {
      ScopedGetMessageHook hook(WM_LBUTTONDOWN);
      RunTouchMove(win, {}, {.out_update_handled = &update_handled});
    }

    EXPECT_TRUE(update_handled);
    EXPECT_EQ(1, flush_calls);
    EXPECT_EQ(win.hwnd, flushed_hwnd);
    EXPECT_EQ(static_cast<UINT>(WM_POINTERUPDATE), flushed_message);
    EXPECT_EQ(MAKEWPARAM(kPrimaryId, static_cast<WORD>((POINTER_FLAG_UPDATE |
                                                        TouchContactFlags()) &
                                                       0xFFFF)),
              flushed_w_param);
    EXPECT_EQ(MA_NOACTIVATE, mouse_activate_result);
    EXPECT_EQ(MA_ACTIVATE, ::SendMessage(other.hwnd, WM_MOUSEACTIVATE, 0,
                                         MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)));
    EXPECT_FALSE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
    ExpectScMoveResult(win, histograms, Outcome::kPromotedAfterFlush);
  }

  // Non-client `WM_NCPOINTERUPDATE` is also tracked as an in-flight primary
  // update, forwarded to `DefWindowProc()`, and marked handled on unwind.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    int flush_calls = 0;
    UINT flushed_message = 0;
    WPARAM flushed_w_param = 0;
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&win, &flush_calls, &flushed_message, &flushed_w_param](
                HWND, UINT message, WPARAM w_param, LPARAM) {
              ++flush_calls;
              flushed_message = message;
              flushed_w_param = w_param;
              ASSERT_TRUE(win.Post(WM_NCLBUTTONDOWN, HTCAPTION));
            }));

    bool ran = false;
    ScopedPreTargetHandler handler(
        win.widget.get(),
        base::BindLambdaForTesting([&win, &ran](ui::Event* event) {
          if (!ran && event->type() == ui::EventType::kTouchMoved) {
            ran = true;
            win.RunMove();
          }
        }));
    bool update_handled = false;
    {
      ScopedGetMessageHook hook(WM_NCLBUTTONDOWN);
      win.Touch(WM_POINTERDOWN, POINTER_FLAG_DOWN | TouchContactFlags(),
                {50, 50});
      update_handled = win.Touch(WM_NCPOINTERUPDATE,
                                 POINTER_FLAG_UPDATE | TouchContactFlags());
      win.Touch(WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY);
    }

    EXPECT_TRUE(ran);
    EXPECT_TRUE(update_handled);
    EXPECT_EQ(1, flush_calls);
    EXPECT_EQ(static_cast<UINT>(WM_NCPOINTERUPDATE), flushed_message);
    EXPECT_EQ(MAKEWPARAM(kPrimaryId, HTCAPTION), flushed_w_param);
    EXPECT_FALSE(PopMsg(WM_NCLBUTTONDOWN, win.hwnd));
    ExpectScMoveResult(win, histograms, Outcome::kPromotedAfterFlush);
  }
}

// Off-stack caller (after `WM_POINTERDOWN` unwinds) still promotes from a
// queued press via non-blocking `PeekMessage()`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       OffStackCallerPromotesFromQueuedPress) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  win.Touch(WM_POINTERDOWN, POINTER_FLAG_DOWN | TouchContactFlags(), {50, 50});

  bool task_ran = false;
  base::RunLoop outer_loop;
  const auto task = PostTask([&win, &task_ran, &outer_loop]() {
    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
    win.RunMove();
    task_ran = true;
    outer_loop.Quit();
  });
  outer_loop.Run();

  // `RunMoveLoop()` exited without mouse-up, so the primary touch contact must
  // remain active until `WM_POINTERUP`.
  EXPECT_TRUE(
      TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
          kPrimaryId));
  win.Touch(WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY);
  EXPECT_TRUE(task_ran);
  ExpectScMoveResult(win, histograms, Outcome::kPromotedAfterFlush);
}

// Records `Result=true` when the move loop finishes with mouse-up and clears
// the tracked active primary contact.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       RecordsResultTrueWhenMoveLoopCompletesWithMouseUp) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  win.sys->set_on_sys_command(base::BindLambdaForTesting(
      [&win]() { win.Api().SimulateMoveLoopMouseUpForTesting(); }));
  {
    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    EXPECT_EQ(
        Widget::MoveLoopResult::kSuccessful,
        RunTouchMove(win, {{WM_LBUTTONDOWN, MK_LBUTTON}}, {.send_up = false}));
  }
  ExpectScMoveResult(win, histograms, Outcome::kPromotedAfterFlush,
                     /*move_result=*/true);

  // Active contact should have been cleared on successful mouse-up.
  win.sys->set_on_sys_command({});
  base::HistogramTester follow_up_histograms;
  win.RunMove();
  ExpectMoveLoopUma(follow_up_histograms, Outcome::kNoActiveTouchPointer);
}

// Returns `kNotPromotedAfterFlush` without entering `SC_MOVE` when neither
// the `DefWindowProc()` flush nor `PeekMessage()` promotes `VK_LBUTTON`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       ReturnsNotPromotedAfterFlushWhenNoPressQueued) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  EXPECT_EQ(Widget::MoveLoopResult::kCanceled, RunTouchMove(win));
  EXPECT_EQ(0, win.sys->count());
  ExpectMoveLoopUma(histograms, Outcome::kNotPromotedAfterFlush);
}

// Promotes across source, target, and a third floating window, consuming the
// promoted `WM_LBUTTONDOWN` without delivering an Aura left mouse press,
// anchoring `SC_MOVE` on its screen coordinates, and leaving unrelated
// right-button messages untouched in the queue.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       PromotesAcrossSourceTargetAndThirdWindow) {
  enum class Receiver { kSource, kTarget, kThird };
  constexpr POINT kPressClientPt = {45, 55};

  for (Receiver receiver_kind :
       {Receiver::kSource, Receiver::kTarget, Receiver::kThird}) {
    SCOPED_TRACE(static_cast<int>(receiver_kind));
    base::HistogramTester histograms;
    TestWindow src = CreateShownWindow(/*intercept=*/false, 100);
    TestWindow dst = CreateShownWindow(/*intercept=*/true, 320);
    TestWindow third =
        receiver_kind == Receiver::kThird
            ? CreateShownWindow(/*intercept=*/false, 540,
                                Widget::InitParams::Activatable::kYes,
                                ui::ZOrderLevel::kFloatingWindow)
            : TestWindow{};
    if (receiver_kind == Receiver::kThird) {
      EXPECT_NE(0, ::GetWindowLong(third.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST);
    }

    const TestWindow& receiver = receiver_kind == Receiver::kSource   ? src
                                 : receiver_kind == Receiver::kTarget ? dst
                                                                      : third;
    int mouse_pressed_count = 0;
    ScopedPreTargetHandler observer(
        receiver.widget.get(),
        base::BindLambdaForTesting([&mouse_pressed_count](ui::Event* event) {
          if (event->type() == ui::EventType::kMousePressed &&
              event->AsMouseEvent()->IsOnlyLeftMouseButton()) {
            ++mouse_pressed_count;
          }
        }));
    POINT expected_screen_pt = kPressClientPt;
    ASSERT_TRUE(::ClientToScreen(receiver.hwnd, &expected_screen_pt));

    {
      ScopedGetMessageHook hook(WM_LBUTTONDOWN);
      DispatchTouch(src, [&dst, &third, &receiver, receiver_kind]() {
        if (receiver_kind == Receiver::kThird) {
          ASSERT_TRUE(third.Post(WM_RBUTTONDOWN, MK_RBUTTON));
        }
        ASSERT_TRUE(
            receiver.Post(WM_LBUTTONDOWN, MK_LBUTTON,
                          MAKELPARAM(kPressClientPt.x, kPressClientPt.y)));
        dst.RunMove();
      });
    }

    EXPECT_EQ(0, mouse_pressed_count);
    ExpectScMoveResult(dst, histograms, Outcome::kPromotedAfterFlush);
    EXPECT_EQ(MAKELPARAM(expected_screen_pt.x, expected_screen_pt.y),
              dst.sys->last_l_param());
    EXPECT_FALSE(PopMsg(WM_LBUTTONDOWN, src.hwnd));
    EXPECT_FALSE(PopMsg(WM_LBUTTONDOWN, dst.hwnd));
    if (receiver_kind == Receiver::kThird) {
      EXPECT_FALSE(PopMsg(WM_LBUTTONDOWN, third.hwnd));
      EXPECT_TRUE(PopMsg(WM_RBUTTONDOWN, third.hwnd));
    }
  }
}

// Rejects `RunMoveLoop()` before `::ReleaseCapture()` (preserving Win32 capture
// and Aura's `mouse_pressed_handler_`) during active promotion or a competing
// native size/move, menu, or drag-and-drop loop, while mouse-sourced calls
// remain unblocked during competing loops.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       RejectsMoveLoopDuringPromotionOrCompetingLoop) {
  class FakeDragDropClient : public aura::client::DragDropClient {
   public:
    explicit FakeDragDropClient(bool in_progress) : in_progress_(in_progress) {}

    ui::mojom::DragOperation StartDragAndDrop(
        std::unique_ptr<ui::OSExchangeData> data,
        aura::Window* root_window,
        aura::Window* source_window,
        const gfx::Point& screen_location,
        int allowed_operations,
        ui::mojom::DragEventSource source) override {
      return ui::mojom::DragOperation::kNone;
    }
    void DragCancel() override {}
    bool IsDragDropInProgress() override { return in_progress_; }
    void AddObserver(aura::client::DragDropClientObserver* observer) override {}
    void RemoveObserver(
        aura::client::DragDropClientObserver* observer) override {}

   private:
    const bool in_progress_;
  };

  // Trigger 1: Re-entrant mouse and touch `RunMoveLoop()` during active
  // promotion, while data drags stay suppressed.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    TestWindow other = CreateShownWindow(/*intercept=*/true, 340);
    bool data_drag_suppressed = false;
    {
      ScopedGetMessageHook hook(WM_LBUTTONDOWN);
      auto flush_hook = DesktopWindowTreeHostWinTestApi::
          SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
              [&win, &other, &data_drag_suppressed](
                  HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param) {
                data_drag_suppressed = DesktopDragDropClientWin::
                    IsDragInProgressOrSuppressedForTesting();
                ExpectRejectedPreservingCapture(other,
                                                Widget::MoveLoopSource::kMouse);
                ExpectRejectedPreservingCapture(other,
                                                Widget::MoveLoopSource::kTouch);
                ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
              }));
      DispatchTouch(win, [&win]() { win.RunMove(); });
    }
    EXPECT_TRUE(data_drag_suppressed);
    EXPECT_FALSE(
        DesktopDragDropClientWin::IsDragInProgressOrSuppressedForTesting());
    EXPECT_EQ(1, win.sys->count());
    ExpectScMove(win.sys->last_w_param());
    histograms.ExpectBucketCount(kPromotionOutcomeHistogram,
                                 Outcome::kPromotedAfterFlush, 1);
    histograms.ExpectBucketCount(kPromotionOutcomeHistogram,
                                 Outcome::kAbortedCanceled, 1);
    histograms.ExpectTotalCount(kPromotionOutcomeHistogram, 2);
    histograms.ExpectUniqueSample(kMoveLoopResultHistogram, false, 2);
  }

  // Triggers 2 & 3: Competing native size/move and menu loops on another
  // window.
  for (const auto& [enter_msg, exit_msg] :
       std::initializer_list<std::pair<UINT, UINT>>{
           {WM_ENTERSIZEMOVE, WM_EXITSIZEMOVE},
           {WM_ENTERMENULOOP, WM_EXITMENULOOP}}) {
    SCOPED_TRACE(base::StringPrintf("enter_msg=0x%04x", enter_msg));
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    TestWindow other = CreateShownWindow(/*intercept=*/false, 340);
    ::SendMessage(other.hwnd, enter_msg, 0, 0);
    {
      base::HistogramTester histograms;
      ExpectRejectedPreservingCapture(win, Widget::MoveLoopSource::kTouch,
                                      &histograms);
    }
    if (enter_msg == WM_ENTERSIZEMOVE) {
      ExpectNotBlockedByCompetingLoop(win, Widget::MoveLoopSource::kMouse);
    }
    ::SendMessage(other.hwnd, exit_msg, 0, 0);
  }

  // Trigger 4: Active drag-and-drop loop reported by either the window's own
  // `DragDropClient` or thread-wide
  // `DesktopDragDropClientWin::IsDragInProgress()`.
  {
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    aura::Window* root = win.widget->GetNativeWindow()->GetRootWindow();
    aura::client::DragDropClient* previous_client =
        aura::client::GetDragDropClient(root);
    FakeDragDropClient active_drag_client(/*in_progress=*/true);
    aura::client::SetDragDropClient(root, &active_drag_client);
    {
      base::HistogramTester histograms;
      ExpectRejectedPreservingCapture(win, Widget::MoveLoopSource::kTouch,
                                      &histograms);
    }
    ExpectNotBlockedByCompetingLoop(win, Widget::MoveLoopSource::kMouse);
    aura::client::SetDragDropClient(root, previous_client);
  }
  // Window's own `DragDropClient` reports false, so rejection must come from
  // thread-wide `DesktopDragDropClientWin::IsDragInProgress()`.
  {
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    aura::Window* root = win.widget->GetNativeWindow()->GetRootWindow();
    aura::client::DragDropClient* previous_client =
        aura::client::GetDragDropClient(root);
    FakeDragDropClient inactive_drag_client(/*in_progress=*/false);
    aura::client::SetDragDropClient(root, &inactive_drag_client);
    {
      auto drag_in_progress =
          DesktopDragDropClientWin::ScopedDragInProgressForTesting();
      base::HistogramTester histograms;
      ExpectRejectedPreservingCapture(win, Widget::MoveLoopSource::kTouch,
                                      &histograms);
      ExpectNotBlockedByCompetingLoop(win, Widget::MoveLoopSource::kMouse);
    }
    aura::client::SetDragDropClient(root, previous_client);
  }
}

// Calling `RunMoveLoop()` on an already-closing window during a competing modal
// loop returns `kCanceled` without releasing the competing window's capture or
// emitting UMA.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       ClosingWindowDuringCompetingLoopSkipsUmaAndPreservesCapture) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
  TestWindow other = CreateShownWindow(/*intercept=*/true, 340);
  ::SendMessage(other.hwnd, WM_ENTERMENULOOP, FALSE, 0);
  ::SetCapture(other.hwnd);
  const bool other_had_capture = (::GetCapture() == other.hwnd);
  WidgetDestroyedWaiter destroyed_waiter(win.widget.get());
  win.widget->Close();

  EXPECT_EQ(HWNDMessageHandler::MoveLoopResult::kRejected,
            win.Api().GetHwndMessageHandler()->RunMoveLoop(
                {}, /*hide_on_escape=*/false, /*is_touch_move=*/true));
  EXPECT_EQ(Widget::MoveLoopResult::kCanceled,
            win.RunMove(Widget::MoveLoopSource::kTouch));
  if (other_had_capture) {
    EXPECT_EQ(other.hwnd, ::GetCapture());
    if (::GetCapture() == other.hwnd) {
      ::ReleaseCapture();
    }
  }
  EXPECT_EQ(0, win.sys->count());
  histograms.ExpectTotalCount(kPromotionOutcomeHistogram, 0);
  histograms.ExpectTotalCount(kMoveLoopResultHistogram, 0);
  ::SendMessage(other.hwnd, WM_EXITMENULOOP, FALSE, 0);
  destroyed_waiter.Wait();
}

// Non-client `WM_NCPOINTERUPDATE` carries a hit-test code in `HIWORD(w_param)`
// and clears active touch tracking in `OnPointerEvent()` when
// `::GetPointerType()` fails.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       NonClientPointerUpdateGetPointerTypeFailureAbortsPromotion) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  auto flush_hook =
      DesktopWindowTreeHostWinTestApi::SetTouchPromotionDefWindowProcForTesting(
          base::BindLambdaForTesting([&win](HWND, UINT, WPARAM, LPARAM) {
            ::SendMessage(win.hwnd, WM_NCPOINTERUPDATE,
                          MAKEWPARAM(kPrimaryId, HTCAPTION), 0);
            ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
          }));
  ScopedGetMessageHook hook(WM_LBUTTONDOWN);
  EXPECT_EQ(Widget::MoveLoopResult::kCanceled, RunTouchMove(win));
  EXPECT_EQ(0, win.sys->count());
  ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
}

// Skips promotion and `SC_MOVE` when the window cannot enter a move loop
// (fullscreen, disabled, or minimized), both before `::ReleaseCapture()`
// (preserving capture) and if the window transitions during
// `::ReleaseCapture()`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       SkipsPromotionWhenWindowCannotEnterMoveLoop) {
  const auto set_ineligible = [](const TestWindow& win, int state,
                                 bool ineligible) {
    if (state == 0) {
      win.widget->SetFullscreen(ineligible);
    } else if (state == 1) {
      ::EnableWindow(win.hwnd, ineligible ? FALSE : TRUE);
    } else if (ineligible) {
      ::ShowWindow(win.hwnd, SW_MINIMIZE);
      ASSERT_TRUE(::IsIconic(win.hwnd));
    } else {
      ::ShowWindow(win.hwnd, SW_RESTORE);
    }
  };

  for (int state = 0; state < 3; ++state) {
    SCOPED_TRACE(base::StringPrintf("pre_release_state=%d", state));
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    int flush_calls = 0;
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&flush_calls](HWND, UINT, WPARAM, LPARAM) { ++flush_calls; }));

    bool had_capture = false;
    bool capture_preserved = false;
    const bool update_handled = DispatchTouch(
        win,
        [&]() {
          set_ineligible(win, state, true);
          ::SetCapture(win.hwnd);
          had_capture = (::GetCapture() == win.hwnd);
          ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
          EXPECT_EQ(HWNDMessageHandler::MoveLoopResult::kRejected,
                    win.Api().GetHwndMessageHandler()->RunMoveLoop(
                        {}, /*hide_on_escape=*/false, /*is_touch_move=*/true));
          capture_preserved = (::GetCapture() == win.hwnd);
          if (had_capture && capture_preserved) {
            ::ReleaseCapture();
          }
        },
        /*send_up=*/true, ui::EventType::kTouchMoved);
    EXPECT_FALSE(update_handled);
    if (had_capture) {
      EXPECT_TRUE(capture_preserved);
    }
    EXPECT_EQ(0, flush_calls);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedCanceled);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
    set_ineligible(win, state, false);
  }

  // Transitioning to an ineligible state synchronously during
  // `::ReleaseCapture()` aborts before promotion without flushing or consuming
  // `WM_LBUTTONDOWN`.
  for (int state = 0; state < 3; ++state) {
    SCOPED_TRACE(base::StringPrintf("during_release_state=%d", state));
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    int flush_calls = 0;
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&flush_calls](HWND, UINT, WPARAM, LPARAM) { ++flush_calls; }));
    ::SetCapture(win.hwnd);
    ASSERT_EQ(win.hwnd, ::GetCapture());
    bool transitioned = false;
    win.sys->set_on_capture_changed(base::BindLambdaForTesting([&]() {
      if (!transitioned) {
        transitioned = true;
        set_ineligible(win, state, true);
      }
    }));

    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled,
              RunTouchMove(win, {{WM_LBUTTONDOWN, MK_LBUTTON}}));
    EXPECT_TRUE(transitioned);
    EXPECT_EQ(0, flush_calls);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedCanceled);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
    set_ineligible(win, state, false);
  }
}

// Synchronous `WM_CANCELMODE` arriving during `::ReleaseCapture()` or
// `Promote()` aborts touch promotion and returns `kCanceled` without entering
// `SC_MOVE` or consuming queued `WM_LBUTTONDOWN`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       CancelModeDuringReleaseCaptureOrPromotionAbortsMoveLoop) {
  // Phase 1: `WM_CANCELMODE` during `::ReleaseCapture()`.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    int flush_calls = 0;
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&flush_calls](HWND, UINT, WPARAM, LPARAM) { ++flush_calls; }));
    ::SetCapture(win.hwnd);
    ASSERT_EQ(win.hwnd, ::GetCapture());
    bool canceled_in_capture_changed = false;
    win.sys->set_on_capture_changed(base::BindLambdaForTesting([&]() {
      if (!canceled_in_capture_changed) {
        canceled_in_capture_changed = true;
        win.widget->EndMoveLoop();
      }
    }));

    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled,
              RunTouchMove(win, {{WM_LBUTTONDOWN, MK_LBUTTON}}));
    EXPECT_TRUE(canceled_in_capture_changed);
    EXPECT_EQ(0, flush_calls);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedCanceled);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
  }

  // Phase 2: `WM_CANCELMODE` during `Promote()` immediately disarms activation
  // suppression and leaves queued `WM_LBUTTONDOWN` unconsumed.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    TestWindow other = CreateShownWindow(/*intercept=*/false, 340);
    bool prevents_before = false;
    bool prevents_after = true;
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&win, &other, &prevents_before, &prevents_after](HWND, UINT,
                                                              WPARAM, LPARAM) {
              auto* event_target = static_cast<ui::WindowEventTarget*>(
                  other.Api().GetHwndMessageHandler());
              prevents_before =
                  event_target->ShouldPreventMouseActivate(WM_LBUTTONDOWN);
              win.widget->EndMoveLoop();
              prevents_after =
                  event_target->ShouldPreventMouseActivate(WM_LBUTTONDOWN);
              ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
            }));

    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, RunTouchMove(win));
    EXPECT_TRUE(prevents_before);
    EXPECT_FALSE(prevents_after);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedCanceled);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
  }
}

// Entering a competing native size/move or menu modal loop during active
// promotion immediately disarms activation suppression, leaves subsequent
// queued touch presses unconsumed, and aborts promotion with
// `kAbortedCanceled`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       AbortsAndDisarmsWhenCompetingModalLoopEnteredDuringPromotion) {
  constexpr LPARAM kTouchPressPos = MAKELPARAM(20, 20);

  for (const auto& [enter_msg, exit_msg] :
       std::initializer_list<std::pair<UINT, UINT>>{
           {WM_ENTERSIZEMOVE, WM_EXITSIZEMOVE},
           {WM_ENTERMENULOOP, WM_EXITMENULOOP}}) {
    SCOPED_TRACE(base::StringPrintf("enter_msg=0x%04x", enter_msg));
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    TestWindow other = CreateShownWindow(/*intercept=*/false, 340);

    bool flush_ran = false;
    LRESULT activate_before = 0;
    LRESULT activate_after = 0;
    bool prevents_before = false;
    bool prevents_after = true;
    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    {
      ScopedGetMessageHook hook(WM_LBUTTONDOWN);
      auto flush_hook = DesktopWindowTreeHostWinTestApi::
          SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
              [&win, &other, enter_msg, exit_msg, &flush_ran, &activate_before,
               &activate_after, &prevents_before, &prevents_after](
                  HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param) {
                flush_ran = true;
                // Query `WM_MOUSEACTIVATE` on `other` (which has no active
                // touch-down debounce context) so suppression is driven solely
                // by `TouchMoveLoopPromoter`.
                auto* event_target = static_cast<ui::WindowEventTarget*>(
                    other.Api().GetHwndMessageHandler());
                prevents_before =
                    event_target->ShouldPreventMouseActivate(WM_LBUTTONDOWN);
                activate_before =
                    ::SendMessage(other.hwnd, WM_MOUSEACTIVATE, 0,
                                  MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));

                ::SendMessage(other.hwnd, enter_msg, 0, 0);
                prevents_after =
                    event_target->ShouldPreventMouseActivate(WM_LBUTTONDOWN);
                activate_after =
                    ::SendMessage(other.hwnd, WM_MOUSEACTIVATE, 0,
                                  MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));

                ASSERT_TRUE(
                    win.Post(WM_LBUTTONDOWN, MK_LBUTTON, kTouchPressPos));
                ::SendMessage(other.hwnd, exit_msg, 0, 0);
              }));
      result = RunTouchMove(win);
    }

    EXPECT_TRUE(flush_ran);
    EXPECT_TRUE(prevents_before);
    EXPECT_EQ(MA_NOACTIVATE, activate_before);
    EXPECT_FALSE(prevents_after);
    EXPECT_EQ(MA_ACTIVATE, activate_after);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedCanceled);
    MSG remaining = {};
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd, &remaining));
    EXPECT_EQ(kTouchPressPos, remaining.lParam);
  }
}

// Closing the target window (synchronously via `CloseNow()`, asynchronously via
// `Close()`, or during `PeekMessage(PM_REMOVE)`) aborts with
// `kAbortedWindowDestroyed` without UAF or entering `SC_MOVE`; closing the
// source window asynchronously via `Close()` aborts with
// `kAbortedPointerEnded`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       AbortsCleanlyWhenTargetOrSourceWindowClosedDuringPromotion) {
  // Target closed synchronously via `CloseNow()` during flush.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    WidgetDestroyedWaiter destroyed_waiter(win.widget.get());
    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    {
      auto flush_hook = DesktopWindowTreeHostWinTestApi::
          SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
              [&win](HWND, UINT, WPARAM, LPARAM) { win.widget->CloseNow(); }));
      DispatchTouch(
          win, [&win, &result]() { result = win.RunMove(); },
          /*send_up=*/false);
    }
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedWindowDestroyed);
    destroyed_waiter.Wait();
  }

  // Target closed asynchronously via `Close()` during flush must abort before a
  // queued press can enter `SC_MOVE` ahead of the posted `CloseNow()` task.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    WidgetDestroyedWaiter destroyed_waiter(win.widget.get());
    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    {
      ScopedGetMessageHook hook(WM_LBUTTONDOWN);
      auto flush_hook = DesktopWindowTreeHostWinTestApi::
          SetTouchPromotionDefWindowProcForTesting(
              base::BindLambdaForTesting([&win](HWND, UINT, WPARAM, LPARAM) {
                win.widget->Close();
                EXPECT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
              }));
      DispatchTouch(
          win, [&win, &result]() { result = win.RunMove(); },
          /*send_up=*/false);
    }
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedWindowDestroyed);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
    destroyed_waiter.Wait();
  }

  // Source window closed asynchronously via `Close()` during cross-window
  // promotion aborts with `kAbortedPointerEnded`.
  {
    base::HistogramTester histograms;
    TestWindow src = CreateShownWindow(/*intercept=*/false, 100);
    TestWindow dst = CreateShownWindow(/*intercept=*/true, 320);
    WidgetDestroyedWaiter destroyed_waiter(src.widget.get());
    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    {
      ScopedGetMessageHook hook(WM_LBUTTONDOWN);
      auto flush_hook = DesktopWindowTreeHostWinTestApi::
          SetTouchPromotionDefWindowProcForTesting(
              base::BindLambdaForTesting([&src](HWND, UINT, WPARAM, LPARAM) {
                src.widget->Close();
                EXPECT_TRUE(src.Post(WM_LBUTTONDOWN, MK_LBUTTON));
              }));
      DispatchTouch(
          src, [&dst, &result]() { result = dst.RunMove(); },
          /*send_up=*/false);
    }
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, dst.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, src.hwnd));
    destroyed_waiter.Wait();
  }

  // Destroying the target window during the `PeekMessage(PM_REMOVE)` step
  // aborts safely with `kAbortedWindowDestroyed`.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    ScopedGetMessageHook hook(base::BindLambdaForTesting(
        [&win](MSG* msg, bool is_remove, ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd == win.hwnd && msg->message == WM_LBUTTONDOWN) {
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              lbutton->Set(true);
              win.widget->CloseNow();
            }
          }
        }));
    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    DispatchTouch(
        win,
        [&win, &result]() {
          ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10)));
          result = win.RunMove();
        },
        /*send_up=*/false);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedWindowDestroyed);
    EXPECT_FALSE(::IsWindow(win.hwnd));
    EXPECT_TRUE(win.widget->IsClosed());
  }
}

// Pre-`GetPointerType()` pointer-end and invalid messages sent synchronously
// during the `DefWindowProc()` flush abort promotion with
// `kAbortedPointerEnded`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       PreGetPointerTypePointerEndAndInvalidMessagesAbortPromotion) {
  struct SendCase {
    UINT message;
    WORD hi_word;
  };
  const SendCase kSendCases[] = {
      {WM_POINTERUP, POINTER_MESSAGE_FLAG_INRANGE},
      {WM_NCPOINTERUP, POINTER_MESSAGE_FLAG_INRANGE},
      {WM_POINTERCAPTURECHANGED, 0},
      {WM_POINTERUPDATE,
       POINTER_MESSAGE_FLAG_INRANGE | POINTER_MESSAGE_FLAG_PRIMARY},
      {WM_POINTERUPDATE,
       POINTER_MESSAGE_FLAG_INRANGE | POINTER_MESSAGE_FLAG_INCONTACT},
      {WM_POINTERUPDATE, CanceledPointerMessageFlags()},
      {WM_POINTERLEAVE,
       POINTER_MESSAGE_FLAG_INRANGE | POINTER_MESSAGE_FLAG_PRIMARY},
      {WM_POINTERLEAVE, CanceledPointerMessageFlags()},
  };
  for (const SendCase& test_case : kSendCases) {
    SCOPED_TRACE(base::StringPrintf("msg=0x%04x hi=0x%04x", test_case.message,
                                    test_case.hi_word));
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&win, test_case](HWND, UINT, WPARAM, LPARAM) {
              ::SendMessage(win.hwnd, test_case.message,
                            MAKEWPARAM(kPrimaryId, test_case.hi_word), 0);
              ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
            }));
    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, RunTouchMove(win));
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
    EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.hwnd));
  }
}

// Touch abort events through `HandlePointerEventTypeTouchOrNonClient()` abort
// promotion (clearing contact tracking on pointer-end/invalid updates,
// cross-window aborts, and hover updates, and replacing it on a new primary
// press).
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       TouchHandlerAbortEventsClearContactAndAbortPromotion) {
  // Pass-through abort events on the tracked window clear contact tracking and
  // disarm activation suppression before Aura receives the touch event.
  struct TouchAbortCase {
    UINT message;
    POINTER_FLAGS flags;
    ui::EventType expected_event_type;
  };
  const TouchAbortCase kTouchAbortCases[] = {
      {WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY,
       ui::EventType::kTouchReleased},
      {WM_POINTERCAPTURECHANGED,
       POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT |
           POINTER_FLAG_CAPTURECHANGED,
       ui::EventType::kTouchCancelled},
      {WM_POINTERUPDATE, POINTER_FLAG_UPDATE | SecondaryTouchContactFlags(),
       ui::EventType::kTouchMoved},
      {WM_NCPOINTERUPDATE, POINTER_FLAG_UPDATE | SecondaryTouchContactFlags(),
       ui::EventType::kTouchMoved},
      {WM_NCPOINTERUPDATE,
       POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_PRIMARY,
       ui::EventType::kTouchMoved},
  };
  for (const TouchAbortCase& test_case : kTouchAbortCases) {
    SCOPED_TRACE(base::StringPrintf("msg=0x%04x flags=0x%x", test_case.message,
                                    test_case.flags));
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    bool promoting = false;
    bool saw_expected_aura_event = false;
    ScopedPreTargetHandler observer(
        win.widget.get(),
        base::BindLambdaForTesting([&promoting, &saw_expected_aura_event,
                                    test_case](ui::Event* event) {
          if (!promoting || event->type() != test_case.expected_event_type) {
            return;
          }
          saw_expected_aura_event = true;
          EXPECT_FALSE(TouchMoveLoopPromoter::GetForCurrentThread()
                           .IsActivePrimaryPointer(kPrimaryId));
          EXPECT_FALSE(TouchMoveLoopPromoter::GetForCurrentThread()
                           .ShouldPreventMouseActivate(WM_LBUTTONDOWN));
        }));

    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&win, test_case](HWND, UINT, WPARAM, LPARAM) {
              win.Touch(test_case.message, test_case.flags, {95, 95},
                        kPrimaryId);
            }));

    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    DispatchTouch(
        win,
        [&win, &promoting, &result]() {
          promoting = true;
          result = win.RunMove();
          promoting = false;
        },
        /*send_up=*/false);

    EXPECT_TRUE(saw_expected_aura_event);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
    EXPECT_FALSE(
        TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
            kPrimaryId));
  }

  // Hover `WM_POINTERUPDATE` (not in contact) aborts promotion and returns
  // handled without dispatching an Aura touch event.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    bool promoting = false;
    bool saw_any_touch_event = false;
    bool touch_handled = false;
    ScopedPreTargetHandler observer(
        win.widget.get(),
        base::BindLambdaForTesting(
            [&promoting, &saw_any_touch_event](ui::Event* event) {
              if (promoting && event->IsTouchEvent()) {
                saw_any_touch_event = true;
              }
            }));
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&win, &touch_handled](HWND, UINT, WPARAM, LPARAM) {
              touch_handled =
                  win.Touch(WM_POINTERUPDATE,
                            POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE |
                                POINTER_FLAG_PRIMARY,
                            {95, 95}, kPrimaryId);
            }));

    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    DispatchTouch(
        win,
        [&win, &promoting, &result]() {
          promoting = true;
          result = win.RunMove();
          promoting = false;
        },
        /*send_up=*/false);

    EXPECT_TRUE(touch_handled);
    EXPECT_FALSE(saw_any_touch_event);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
    EXPECT_FALSE(
        TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
            kPrimaryId));
  }

  // A new primary `WM_POINTERDOWN` aborts the old contact's promotion and
  // replaces thread-local tracking with the new primary pointer.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    bool promoting = false;
    bool saw_new_press = false;
    ScopedPreTargetHandler observer(
        win.widget.get(),
        base::BindLambdaForTesting(
            [&promoting, &saw_new_press](ui::Event* event) {
              if (!promoting || event->type() != ui::EventType::kTouchPressed) {
                return;
              }
              saw_new_press = true;
              EXPECT_FALSE(TouchMoveLoopPromoter::GetForCurrentThread()
                               .IsActivePrimaryPointer(kPrimaryId));
              EXPECT_FALSE(TouchMoveLoopPromoter::GetForCurrentThread()
                               .ShouldPreventMouseActivate(WM_LBUTTONDOWN));
            }));
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(
            base::BindLambdaForTesting([&win](HWND, UINT, WPARAM, LPARAM) {
              win.Touch(WM_POINTERDOWN, POINTER_FLAG_DOWN | TouchContactFlags(),
                        {95, 95}, kOtherId);
            }));

    Widget::MoveLoopResult result = Widget::MoveLoopResult::kSuccessful;
    DispatchTouch(
        win,
        [&win, &promoting, &result]() {
          promoting = true;
          result = win.RunMove();
          promoting = false;
        },
        /*send_up=*/false);

    EXPECT_TRUE(saw_new_press);
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled, result);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
    EXPECT_FALSE(
        TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
            kPrimaryId));
    EXPECT_TRUE(
        TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
            kOtherId));
    win.Touch(WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY, {95, 95},
              kOtherId);
    EXPECT_FALSE(
        TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
            kOtherId));
  }

  // A pointer-end event arriving on a second window that has never generated an
  // Aura ID for `kPrimaryId` still updates thread-local promoter tracking
  // before returning early.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow(/*intercept=*/true, 100);
    TestWindow other = CreateShownWindow(/*intercept=*/false, 340);
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(
            base::BindLambdaForTesting([&other](HWND, UINT, WPARAM, LPARAM) {
              EXPECT_FALSE(other.Touch(WM_POINTERUP,
                                       POINTER_FLAG_UP | POINTER_FLAG_PRIMARY,
                                       {50, 50}, kPrimaryId));
            }));
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled,
              RunTouchMove(win, {}, {.send_up = false}));
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
    EXPECT_FALSE(
        TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
            kPrimaryId));
  }
}

// Secondary touch events, valid in-contact primary `WM_POINTERUPDATE`, and
// in-contact non-canceled `WM_POINTERLEAVE` during the `DefWindowProc()` flush
// do not abort promotion.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       SecondaryTouchAndValidPrimaryUpdatesDoNotAbortPromotion) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  int secondary_events = 0;
  bool promoting = false;
  ScopedPreTargetHandler observer(
      win.widget.get(),
      base::BindLambdaForTesting(
          [&promoting, &secondary_events](ui::Event* event) {
            if (promoting && event->IsTouchEvent() &&
                event->AsTouchEvent()->pointer_details().id != 0) {
              ++secondary_events;
            }
          }));
  auto flush_hook =
      DesktopWindowTreeHostWinTestApi::SetTouchPromotionDefWindowProcForTesting(
          base::BindLambdaForTesting([&win](HWND, UINT, WPARAM, LPARAM) {
            win.Touch(WM_POINTERDOWN,
                      POINTER_FLAG_DOWN | SecondaryTouchContactFlags(),
                      {30, 30}, kOtherId);
            win.Touch(WM_POINTERUPDATE,
                      POINTER_FLAG_UPDATE | SecondaryTouchContactFlags(),
                      {35, 35}, kOtherId);
            win.Touch(WM_POINTERUP, POINTER_FLAG_UP, {35, 35}, kOtherId);
            ::SendMessage(
                win.hwnd, WM_POINTERUPDATE,
                MAKEWPARAM(kPrimaryId, POINTER_MESSAGE_FLAG_INRANGE |
                                           POINTER_MESSAGE_FLAG_INCONTACT |
                                           POINTER_MESSAGE_FLAG_PRIMARY),
                0);
            ::SendMessage(
                win.hwnd, WM_POINTERLEAVE,
                MAKEWPARAM(kPrimaryId, POINTER_MESSAGE_FLAG_INRANGE |
                                           POINTER_MESSAGE_FLAG_INCONTACT |
                                           POINTER_MESSAGE_FLAG_PRIMARY),
                0);
            ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
          }));
  {
    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    DispatchTouch(win, [&win, &promoting]() {
      promoting = true;
      win.RunMove();
      promoting = false;
    });
  }
  EXPECT_EQ(3, secondary_events);
  ExpectScMoveResult(win, histograms, Outcome::kPromotedAfterFlush);
}

// Capture-change during `WM_POINTERDOWN` marks the dispatch frame ended so
// unwinding `WM_POINTERDOWN` does not record `primary_contact_`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       CaptureChangeDuringPointerDownDoesNotTrackPrimaryContact) {
  base::HistogramTester histograms;
  TestWindow win = CreateShownWindow();
  DispatchTouch(
      win,
      [&win]() {
        ::SendMessage(win.hwnd, WM_POINTERCAPTURECHANGED,
                      MAKEWPARAM(kPrimaryId, 0), 0);
      },
      /*send_up=*/false, ui::EventType::kTouchPressed);
  win.RunMove();
  ExpectScMoveResult(win, histograms, Outcome::kNoActiveTouchPointer);
}

// `OnMouseActivate()` returns `MA_NOACTIVATE` for left-button presses during
// active promotion (beating `MA_NOACTIVATEANDEAT` on a non-activatable window),
// leaves right-button presses unchanged, and disarms once promotion finishes.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       PreventsMouseActivateForLeftPressDuringPromotion) {
  base::HistogramTester histograms;
  TestWindow src = CreateShownWindow(/*intercept=*/false, 100);
  TestWindow dst = CreateShownWindow(
      /*intercept=*/true, 340, Widget::InitParams::Activatable::kNo);
  LRESULT left_result = 0;
  LRESULT right_result = 0;
  bool target_prevents_left = false;
  bool target_prevents_right = true;
  {
    ScopedGetMessageHook hook(WM_LBUTTONDOWN);
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&dst, &left_result, &right_result, &target_prevents_left,
             &target_prevents_right](HWND, UINT, WPARAM, LPARAM) {
              left_result = ::SendMessage(dst.hwnd, WM_MOUSEACTIVATE, 0,
                                          MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));
              right_result =
                  ::SendMessage(dst.hwnd, WM_MOUSEACTIVATE, 0,
                                MAKELPARAM(HTCLIENT, WM_RBUTTONDOWN));
              auto* event_target = static_cast<ui::WindowEventTarget*>(
                  dst.Api().GetHwndMessageHandler());
              target_prevents_left =
                  event_target->ShouldPreventMouseActivate(WM_LBUTTONDOWN);
              target_prevents_right =
                  event_target->ShouldPreventMouseActivate(WM_RBUTTONDOWN);

              ASSERT_TRUE(dst.Post(WM_LBUTTONDOWN, MK_LBUTTON));
            }));
    DispatchTouch(src, [&dst]() { dst.RunMove(); });
  }
  EXPECT_EQ(MA_NOACTIVATE, left_result);
  EXPECT_EQ(MA_NOACTIVATEANDEAT, right_result);
  EXPECT_TRUE(target_prevents_left);
  EXPECT_FALSE(target_prevents_right);
  auto* event_target =
      static_cast<ui::WindowEventTarget*>(dst.Api().GetHwndMessageHandler());
  EXPECT_FALSE(event_target->ShouldPreventMouseActivate(WM_LBUTTONDOWN));
  EXPECT_EQ(MA_NOACTIVATEANDEAT,
            ::SendMessage(dst.hwnd, WM_MOUSEACTIVATE, 0,
                          MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)));
  ExpectScMoveResult(dst, histograms, Outcome::kPromotedAfterFlush);
}

// Destroying a non-`HWNDMessageHandler` child pointer target HWND before
// `RunMoveLoop()` clears the stale contact via `::IsWindow()` and immediately
// returns `kNoActiveTouchPointer`.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       SkipsPromotionWhenChildPointerWindowDestroyed) {
  base::HistogramTester histograms;
  TestWindow src = CreateShownWindow(/*intercept=*/true, 100);
  HWND child_hwnd =
      ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 100,
                        100, src.hwnd, nullptr, nullptr, nullptr);
  ASSERT_TRUE(::IsWindow(child_hwnd));
  src.Touch(WM_POINTERDOWN, POINTER_FLAG_DOWN | TouchContactFlags(), {50, 50},
            kPrimaryId, child_hwnd);
  EXPECT_TRUE(
      TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
          kPrimaryId));
  ASSERT_TRUE(::DestroyWindow(child_hwnd));
  ASSERT_FALSE(::IsWindow(child_hwnd));

  src.RunMove();
  EXPECT_FALSE(
      TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
          kPrimaryId));
  src.Touch(WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY);
  ExpectScMoveResult(src, histograms, Outcome::kNoActiveTouchPointer);
}

// Pen hover does not disturb tracked touch contacts or active promotion, while
// client and non-client pen down (even without `POINTER_FLAG_PRIMARY`) clear
// any tracked touch contact and abort active promotion.
TEST_F(HWNDMessageHandlerTouchMoveLoopTest,
       PenDownClearsTrackedTouchContactAndAbortsPromotion) {
  constexpr POINTER_FLAGS kPenHoverFlags =
      POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE;
  constexpr POINTER_FLAGS kPenDownFlags =
      POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT |
      POINTER_FLAG_FIRSTBUTTON;

  // Pen hover during active promotion does not clear or abort promotion.
  {
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    {
      ScopedGetMessageHook hook(WM_LBUTTONDOWN);
      auto flush_hook = DesktopWindowTreeHostWinTestApi::
          SetTouchPromotionDefWindowProcForTesting(
              base::BindLambdaForTesting([&win](HWND, UINT, WPARAM, LPARAM) {
                win.Pen(WM_POINTERUPDATE, kPenHoverFlags, {60, 60}, kOtherId);
                ASSERT_TRUE(win.Post(WM_LBUTTONDOWN, MK_LBUTTON));
              }));
      DispatchTouch(win, [&win]() { win.RunMove(); });
    }
    ExpectScMoveResult(win, histograms, Outcome::kPromotedAfterFlush);
  }

  // Non-primary client and non-client pen down both clear the tracked touch
  // contact and abort active promotion.
  for (UINT pen_down_msg : {WM_POINTERDOWN, WM_NCPOINTERDOWN}) {
    SCOPED_TRACE(base::StringPrintf("pen_down_msg=0x%04x", pen_down_msg));
    base::HistogramTester histograms;
    TestWindow win = CreateShownWindow();
    auto flush_hook = DesktopWindowTreeHostWinTestApi::
        SetTouchPromotionDefWindowProcForTesting(base::BindLambdaForTesting(
            [&win, pen_down_msg](HWND, UINT, WPARAM, LPARAM) {
              win.Pen(pen_down_msg, kPenDownFlags, {60, 60}, kOtherId);
              if (pen_down_msg == WM_POINTERDOWN) {
                win.Pen(WM_POINTERUP, POINTER_FLAG_UP, {60, 60}, kOtherId);
              }
            }));
    EXPECT_EQ(Widget::MoveLoopResult::kCanceled,
              RunTouchMove(win, {}, {.send_up = false}));
    EXPECT_FALSE(
        TouchMoveLoopPromoter::GetForCurrentThread().IsActivePrimaryPointer(
            kPrimaryId));
    win.Touch(WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_PRIMARY, {50, 50},
              kPrimaryId);
    EXPECT_EQ(0, win.sys->count());
    ExpectMoveLoopUma(histograms, Outcome::kAbortedPointerEnded);
  }
}

}  // namespace
}  // namespace views::test
