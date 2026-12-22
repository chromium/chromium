// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/win/hwnd_message_handler.h"

#include <shobjidl.h>
#include <windows.h>

#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process_handle.h"
#include "base/run_loop.h"
#include "base/task/current_thread.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/ime/mock_input_method.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/win/foreground_helper.h"
#include "ui/base/win/window_event_target.h"
#include "ui/display/types/display_constants.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/win/hwnd_util.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/views_features.h"
#include "ui/views/win/fullscreen_handler.h"
#include "ui/views/win/hwnd_message_handler_delegate.h"

namespace views {

namespace {

class TestHWNDMessageHandlerDelegate : public HWNDMessageHandlerDelegate {
 public:
  TestHWNDMessageHandlerDelegate() {
    mock_input_method_ = std::make_unique<ui::MockInputMethod>(nullptr);
  }
  TestHWNDMessageHandlerDelegate(const TestHWNDMessageHandlerDelegate&) =
      delete;
  TestHWNDMessageHandlerDelegate& operator=(
      const TestHWNDMessageHandlerDelegate&) = delete;
  ~TestHWNDMessageHandlerDelegate() override = default;

  // HWNDMessageHandlerDelegate:
  ui::InputMethod* GetHWNDMessageDelegateInputMethod() override {
    return mock_input_method_.get();
  }
  bool HasNonClientView() const override { return false; }
  FrameMode GetFrameMode() const override { return FrameMode::SYSTEM_DRAWN; }
  void ShowCustomSystemMenu(const gfx::Point& screen_point) override {}
  bool UsesNativeSystemMenu() const override { return true; }
  bool HasFrame() const override { return false; }
  bool ShouldPaintAsActive() const override { return false; }
  void SchedulePaint() override {}
  bool CanResize() const override { return false; }
  bool CanMaximize() const override { return false; }
  bool CanMinimize() const override { return false; }
  bool CanActivate() const override { return false; }
  bool WidgetSizeIsClientSize() const override { return false; }
  bool IsModal() const override { return false; }
  bool IsDragDropInProgress() override { return false; }
  int GetInitialShowState() const override { return SW_SHOWNORMAL; }
  int GetNonClientComponent(const gfx::Point& point) const override {
    return HTNOWHERE;
  }
  void GetWindowMask(const gfx::Size& size_px, SkPath* mask) override {}
  bool GetClientAreaInsets(gfx::Insets* insets,
                           int frame_thickness) const override {
    return false;
  }
  bool GetDwmFrameInsetsInPixels(gfx::Insets* insets) const override {
    return false;
  }
  void GetMinMaxSize(gfx::Size* min_size, gfx::Size* max_size) const override {}
  gfx::Size GetRootViewSize() const override { return gfx::Size(); }
  gfx::Size DIPToScreenSize(const gfx::Size& dip_size) const override {
    return dip_size;
  }
  void ResetWindowControls() override {}
  gfx::NativeViewAccessible GetNativeViewAccessible() override {
    return nullptr;
  }
  gfx::NativeViewAccessible GetParentNativeViewAccessible() override {
    return nullptr;
  }
  void HandleActivationChanged(bool active) override {}
  bool HandleAppCommand(int command) override { return false; }
  void HandleCancelMode() override {}
  void HandleCaptureLost() override {}
  void HandleClose() override { ++close_count_; }
  int close_count() const { return close_count_; }
  bool HandleCommand(int command) override { return false; }
  void HandleAccelerator(const ui::Accelerator& accelerator) override {
    accelerator_handled_count_++;
    last_accelerator_ = accelerator;
  }
  void HandleCreate() override {}

  int accelerator_handled_count() const { return accelerator_handled_count_; }
  const ui::Accelerator& last_accelerator() const { return last_accelerator_; }
  void reset_accelerator_state() {
    accelerator_handled_count_ = 0;
    last_accelerator_ = ui::Accelerator();
  }
  void HandleDestroying() override {}
  void HandleDestroyed() override {}
  bool HandleInitialFocus(ui::mojom::WindowShowState show_state) override {
    return false;
  }
  void HandleDisplayChange() override {}
  void HandleBeginWMSizeMove() override {}
  void HandleEndWMSizeMove() override {}
  void HandleBeginUserResize() override {}
  void HandleEndUserResize() override {}
  void HandleBeginUserDrag() override {}
  void HandleEndUserDrag() override {}
  void HandleMove() override {}
  void HandleWorkAreaChanged() override {}
  void HandleVisibilityChanged(bool visible) override {}
  void HandleWindowMinimizedOrRestored(bool restored) override {}
  void HandleClientSizeChanged(const gfx::Size& new_size) override {}
  void HandleFrameChanged() override {}
  void HandleNativeFocus(HWND last_focused_window) override {}
  void HandleNativeBlur(HWND focused_window) override {}
  bool HandleMouseEvent(ui::MouseEvent* event) override {
    if (mouse_event_callback_) {
      std::move(mouse_event_callback_).Run();
    }
    return false;
  }
  void set_mouse_event_callback(base::OnceClosure callback) {
    mouse_event_callback_ = std::move(callback);
  }
  void HandleKeyEvent(ui::KeyEvent* event) override { ++key_event_count_; }
  int key_event_count() const { return key_event_count_; }
  void HandleTouchEvent(ui::TouchEvent* event) override {}
  bool HandleIMEMessage(UINT message,
                        WPARAM w_param,
                        LPARAM l_param,
                        LRESULT* result) override {
    return false;
  }
  void HandleInputLanguageChange(DWORD character_set,
                                 HKL input_language_id) override {}
  void HandlePaintAccelerated(const gfx::Rect& invalid_rect) override {}
  void HandleMenuLoop(bool in_menu_loop) override {}
  bool PreHandleMSG(UINT message,
                    WPARAM w_param,
                    LPARAM l_param,
                    LRESULT* result) override {
    return false;
  }
  void PostHandleMSG(UINT message, WPARAM w_param, LPARAM l_param) override {}
  bool HandleScrollEvent(ui::ScrollEvent* event) override { return false; }
  bool HandleGestureEvent(ui::GestureEvent* event) override {
    ++gesture_event_count_;
    if (gesture_event_callback_) {
      std::move(gesture_event_callback_).Run();
    }
    return false;
  }
  int gesture_event_count() const { return gesture_event_count_; }
  void set_gesture_event_callback(base::OnceClosure callback) {
    gesture_event_callback_ = std::move(callback);
  }
  void HandleWindowScaleFactorChanged(float window_scale_factor) override {}
  void HandleHeadlessWindowBoundsChanged(const gfx::Rect& bounds) override {}
  HBRUSH GetBackgroundPaintBrush() override { return nullptr; }

 private:
  std::unique_ptr<ui::MockInputMethod> mock_input_method_;
  int accelerator_handled_count_ = 0;
  ui::Accelerator last_accelerator_;
  int key_event_count_ = 0;
  int gesture_event_count_ = 0;
  int close_count_ = 0;
  base::OnceClosure mouse_event_callback_;
  base::OnceClosure gesture_event_callback_;
};

class ActivatableHWNDMessageHandlerDelegate
    : public TestHWNDMessageHandlerDelegate {
 public:
  // TestHWNDMessageHandlerDelegate:
  bool CanActivate() const override { return true; }
};

class FakeTaskbarList2
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          ITaskbarList2> {
 public:
  FakeTaskbarList2() = default;

  void set_mark_fullscreen_callback(base::OnceClosure callback) {
    mark_fullscreen_callback_ = std::move(callback);
  }

  // ITaskbarList:
  IFACEMETHODIMP HrInit() override { return S_OK; }
  IFACEMETHODIMP AddTab(HWND hwnd) override { return E_NOTIMPL; }
  IFACEMETHODIMP DeleteTab(HWND hwnd) override { return E_NOTIMPL; }
  IFACEMETHODIMP ActivateTab(HWND hwnd) override { return E_NOTIMPL; }
  IFACEMETHODIMP SetActiveAlt(HWND hwnd) override { return E_NOTIMPL; }

  // ITaskbarList2:
  IFACEMETHODIMP MarkFullscreenWindow(HWND hwnd, BOOL fullscreen) override {
    if (mark_fullscreen_callback_) {
      std::move(mark_fullscreen_callback_).Run();
    }
    return S_OK;
  }

 private:
  base::OnceClosure mark_fullscreen_callback_;
};

// Brings `hwnd` to the foreground. ::SetForegroundWindow() fails if a window of
// another process is in the foreground and this process didn't receive the last
// input event, so use ForegroundHelper to send input and close stray foreign
// foreground windows (see ui_test_utils::ShowAndFocusNativeWindow()).
void EnsureForeground(HWND hwnd) {
  for (int attempt = 0; attempt < 5; ++attempt) {
    if (::GetForegroundWindow() == hwnd) {
      return;
    }
    ui::ForegroundHelper::SetForeground(hwnd);

    HWND foreground = ::GetForegroundWindow();
    if (foreground == hwnd) {
      return;
    }

    // Describe the window that holds the foreground, to help diagnose failures.
    wchar_t title[256] = {};
    ::GetWindowText(foreground, title, std::size(title));
    DWORD process_id = 0;
    ::GetWindowThreadProcessId(foreground, &process_id);
    LOG(ERROR)
        << "Failed to bring window to the foreground. Foreground window: "
        << foreground << ", class: " << gfx::GetClassName(foreground)
        << ", title: " << title << ", process id: " << process_id;

    if (!foreground || process_id == base::GetCurrentProcId()) {
      break;
    }

    // Attempt to close a stray window left behind by a previous test/task.
    ::PostMessage(foreground, WM_CLOSE, 0, 0);
    if (!base::test::RunUntil(
            [&]() { return ::GetForegroundWindow() != foreground; })) {
      break;
    }
  }
}

// Returns true if `above` is higher than `below` in the z-order.
bool IsWindowAbove(HWND above, HWND below) {
  for (HWND w = ::GetWindow(below, GW_HWNDPREV); w;
       w = ::GetWindow(w, GW_HWNDPREV)) {
    if (w == above) {
      return true;
    }
  }
  return false;
}

// Closes the window if still open and schedules deferred destruction via
// `DestroyHandler()`, matching `DesktopWindowTreeHostWin` teardown.
struct HWNDMessageHandlerDeleter {
  void operator()(HWNDMessageHandler* handler) const {
    handler->CloseNow();
    handler->DestroyHandler();
  }
};

using ScopedHWNDMessageHandler =
    std::unique_ptr<HWNDMessageHandler, HWNDMessageHandlerDeleter>;

ScopedHWNDMessageHandler CreateTestHandler(HWNDMessageHandlerDelegate* delegate,
                                           const std::string& debugging_id) {
  return ScopedHWNDMessageHandler(
      HWNDMessageHandler::Create(delegate, debugging_id).release());
}

}  // namespace

using HWNDMessageHandlerTest = test::DesktopWidgetTestInteractive;

TEST_F(HWNDMessageHandlerTest, Init) {
  TestHWNDMessageHandlerDelegate delegate;
  ScopedHWNDMessageHandler handler = CreateTestHandler(&delegate, "test");
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());
}

TEST_F(HWNDMessageHandlerTest, GetOwnedWindows) {
  TestHWNDMessageHandlerDelegate parent_delegate;
  ScopedHWNDMessageHandler parent_handler =
      CreateTestHandler(&parent_delegate, "parent");
  ASSERT_TRUE(parent_handler);
  parent_handler->Init(nullptr, gfx::Rect(0, 0, 200, 200));
  ASSERT_TRUE(parent_handler->hwnd());

  TestHWNDMessageHandlerDelegate child_delegate;
  ScopedHWNDMessageHandler child_handler =
      CreateTestHandler(&child_delegate, "child");
  ASSERT_TRUE(child_handler);
  child_handler->set_window_style(WS_POPUP);
  child_handler->Init(parent_handler->hwnd(), gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(child_handler->hwnd());

  std::vector<HWND> owned_windows = parent_handler->GetOwnedWindows();
  ASSERT_EQ(1u, owned_windows.size());
  EXPECT_TRUE(std::ranges::contains(owned_windows, child_handler->hwnd()));

  child_handler->CloseNow();
  parent_handler->CloseNow();
}

TEST_F(HWNDMessageHandlerTest, GetOwnedWindows_Depth3) {
  TestHWNDMessageHandlerDelegate grandparent_delegate;
  ScopedHWNDMessageHandler grandparent_handler =
      CreateTestHandler(&grandparent_delegate, "grandparent");
  ASSERT_TRUE(grandparent_handler);
  grandparent_handler->Init(nullptr, gfx::Rect(0, 0, 300, 300));
  ASSERT_TRUE(grandparent_handler->hwnd());

  TestHWNDMessageHandlerDelegate parent1_delegate;
  ScopedHWNDMessageHandler parent1_handler =
      CreateTestHandler(&parent1_delegate, "parent1");
  ASSERT_TRUE(parent1_handler);
  parent1_handler->set_window_style(WS_POPUP);
  parent1_handler->Init(grandparent_handler->hwnd(), gfx::Rect(0, 0, 200, 200));
  ASSERT_TRUE(parent1_handler->hwnd());

  TestHWNDMessageHandlerDelegate parent2_delegate;
  ScopedHWNDMessageHandler parent2_handler =
      CreateTestHandler(&parent2_delegate, "parent2");
  ASSERT_TRUE(parent2_handler);
  parent2_handler->set_window_style(WS_POPUP);
  parent2_handler->Init(grandparent_handler->hwnd(), gfx::Rect(0, 0, 50, 50));
  ASSERT_TRUE(parent2_handler->hwnd());

  TestHWNDMessageHandlerDelegate child_delegate;
  ScopedHWNDMessageHandler child_handler =
      CreateTestHandler(&child_delegate, "child");
  ASSERT_TRUE(child_handler);
  child_handler->set_window_style(WS_POPUP);
  child_handler->Init(parent1_handler->hwnd(), gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(child_handler->hwnd());

  std::vector<HWND> owned_windows = grandparent_handler->GetOwnedWindows();
  ASSERT_EQ(3u, owned_windows.size());
  EXPECT_TRUE(std::ranges::contains(owned_windows, parent1_handler->hwnd()));
  EXPECT_TRUE(std::ranges::contains(owned_windows, parent2_handler->hwnd()));
  EXPECT_TRUE(std::ranges::contains(owned_windows, child_handler->hwnd()));

  child_handler->CloseNow();
  parent2_handler->CloseNow();
  parent1_handler->CloseNow();
  grandparent_handler->CloseNow();
}

// Tests that SC_KEYMENU (Alt key) is suppressed when mouse is locked
// (pointer lock is active).
TEST_F(HWNDMessageHandlerTest, AltKeySuppressedWhenMouseLocked) {
  TestHWNDMessageHandlerDelegate delegate;
  ScopedHWNDMessageHandler handler = CreateTestHandler(&delegate, "test");
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  // Without mouse lock, SC_KEYMENU should trigger HandleAccelerator.
  EXPECT_FALSE(handler->mouse_locked());
  delegate.reset_accelerator_state();
  ::SendMessage(handler->hwnd(), WM_SYSCOMMAND, SC_KEYMENU, 0);
  EXPECT_EQ(1, delegate.accelerator_handled_count());

  // With mouse lock, SC_KEYMENU should be suppressed.
  handler->set_mouse_locked(true);
  EXPECT_TRUE(handler->mouse_locked());
  delegate.reset_accelerator_state();
  ::SendMessage(handler->hwnd(), WM_SYSCOMMAND, SC_KEYMENU, 0);
  EXPECT_EQ(0, delegate.accelerator_handled_count());

  // After unlocking, SC_KEYMENU should work again.
  handler->set_mouse_locked(false);
  EXPECT_FALSE(handler->mouse_locked());
  delegate.reset_accelerator_state();
  ::SendMessage(handler->hwnd(), WM_SYSCOMMAND, SC_KEYMENU, 0);
  EXPECT_EQ(1, delegate.accelerator_handled_count());

  handler->CloseNow();
}

// Tests that enabling/disabling WM_INPUT mode properly resets the tracked
// button state to avoid stale state when pointer lock is toggled.
TEST_F(HWNDMessageHandlerTest, RawInputButtonStateResetOnDisable) {
  TestHWNDMessageHandlerDelegate delegate;
  ScopedHWNDMessageHandler handler = CreateTestHandler(&delegate, "test");
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  // Initially not using WM_INPUT.
  EXPECT_FALSE(handler->using_wm_input());
  EXPECT_EQ(ui::EF_NONE, handler->raw_input_button_state_for_testing());

  // Enable WM_INPUT mode (simulating pointer lock).
  handler->set_using_wm_input(true);
  EXPECT_TRUE(handler->using_wm_input());
  EXPECT_EQ(ui::EF_NONE, handler->raw_input_button_state_for_testing());

  // Simulate some button state being tracked (e.g., left button down).
  handler->set_raw_input_button_state_for_testing(ui::EF_LEFT_MOUSE_BUTTON);
  EXPECT_EQ(ui::EF_LEFT_MOUSE_BUTTON,
            handler->raw_input_button_state_for_testing());

  // Disable WM_INPUT mode - this should reset button state to EF_NONE.
  handler->set_using_wm_input(false);
  EXPECT_FALSE(handler->using_wm_input());
  EXPECT_EQ(ui::EF_NONE, handler->raw_input_button_state_for_testing());

  handler->CloseNow();
}

TEST_F(HWNDMessageHandlerTest, UsesNativeSystemMenuControlsCapture) {
  class MockDelegate : public TestHWNDMessageHandlerDelegate {
   public:
    void set_uses_native_system_menu(bool uses) { uses_native_ = uses; }
    bool UsesNativeSystemMenu() const override { return uses_native_; }
    void ShowCustomSystemMenu(const gfx::Point& screen_point) override {}

   private:
    bool uses_native_ = true;
  };

  MockDelegate delegate;
  ScopedHWNDMessageHandler handler = CreateTestHandler(&delegate, "test");
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  // Case 1: UsesNativeSystemMenu is true.
  delegate.set_uses_native_system_menu(true);

  ::SetCapture(nullptr);  // Clear capture first.
  ::SendMessage(handler->hwnd(), WM_NCRBUTTONDOWN, HTCAPTION,
                MAKELPARAM(10, 10));

  EXPECT_EQ(handler->hwnd(), ::GetCapture());

  // Clean up capture.
  ::ReleaseCapture();

  // Case 2: UsesNativeSystemMenu is false.
  delegate.set_uses_native_system_menu(false);

  ::SetCapture(nullptr);  // Clear capture first.
  ::SendMessage(handler->hwnd(), WM_NCRBUTTONDOWN, HTCAPTION,
                MAKELPARAM(10, 10));

  EXPECT_NE(handler->hwnd(), ::GetCapture());

  handler->CloseNow();
}

TEST_F(HWNDMessageHandlerTest, DeferredDestruction) {
  TestHWNDMessageHandlerDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  handler->DestroyHandler();

  EXPECT_TRUE(weak_handler);
  EXPECT_TRUE(weak_handler->delete_pending_);

  ui::WindowEventTarget* target = weak_handler.get();
  ASSERT_TRUE(target);
  bool handled = false;
  target->HandlePointerMessage(WM_POINTERDOWN, 0, 0, &handled);
  EXPECT_FALSE(handled);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_handler; }));

  EXPECT_FALSE(weak_handler);
}

TEST_F(HWNDMessageHandlerTest, DeferredDestructionInWindowEventTarget) {
  TestHWNDMessageHandlerDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  ui::WindowEventTarget* target = handler;
  bool callback_ran = false;
  bool nested_task_ran = false;
  delegate.set_mouse_event_callback(base::BindLambdaForTesting([&]() {
    callback_ran = true;
    handler->DestroyHandler();
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          nested_task_ran = true;
          ASSERT_TRUE(weak_handler);
          EXPECT_TRUE(weak_handler->delete_pending_);

          bool key_handled = true;
          target->HandleKeyboardMessage(WM_KEYDOWN, VK_RETURN, 0, &key_handled);
          EXPECT_FALSE(key_handled);
          EXPECT_EQ(0, delegate.key_event_count());
        }));
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    EXPECT_TRUE(weak_handler);
    EXPECT_TRUE(weak_handler->delete_pending_);
  }));

  bool handled = false;
  target->HandleMouseMessage(WM_MOUSEMOVE, 0, 0, &handled);
  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(nested_task_ran);
  EXPECT_TRUE(handled);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_handler; }));

  EXPECT_FALSE(weak_handler);
}

TEST_F(HWNDMessageHandlerTest, DeferredDestructionInWindowEventTargetGesture) {
  TestHWNDMessageHandlerDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  ui::WindowEventTarget* target = handler;
  bool callback_ran = false;
  bool nested_task_ran = false;
  delegate.set_gesture_event_callback(base::BindLambdaForTesting([&]() {
    callback_ran = true;
    handler->DestroyHandler();
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          nested_task_ran = true;
          ASSERT_TRUE(weak_handler);
          EXPECT_TRUE(weak_handler->delete_pending_);

          target->ApplyPinchZoomScale(2.0f);
          EXPECT_EQ(1, delegate.gesture_event_count());
        }));
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    EXPECT_TRUE(weak_handler);
    EXPECT_TRUE(weak_handler->delete_pending_);
  }));

  target->ApplyPinchZoomScale(1.5f);
  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(nested_task_ran);
  EXPECT_EQ(1, delegate.gesture_event_count());

  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_handler; }));

  EXPECT_FALSE(weak_handler);
}

TEST_F(HWNDMessageHandlerTest, DeferredOnClose) {
  TestHWNDMessageHandlerDelegate delegate;
  std::unique_ptr<HWNDMessageHandler> handler(
      HWNDMessageHandler::Create(&delegate, "test"));
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  // Sending WM_CLOSE must not invoke HandleClose() synchronously, and
  // back-to-back WM_CLOSE messages before the posted task runs must coalesce.
  ::SendMessage(handler->hwnd(), WM_CLOSE, 0, 0);
  ::SendMessage(handler->hwnd(), WM_CLOSE, 0, 0);
  EXPECT_EQ(0, delegate.close_count());

  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  EXPECT_EQ(1, delegate.close_count());

  // After the first HandleCloseAsync() runs (for example, if close was
  // cancelled), a subsequent WM_CLOSE must still be dispatched asynchronously.
  ::SendMessage(handler->hwnd(), WM_CLOSE, 0, 0);
  EXPECT_EQ(1, delegate.close_count());

  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  EXPECT_EQ(2, delegate.close_count());

  handler->CloseNow();
}

TEST_F(HWNDMessageHandlerTest, DeferredOnCloseAfterDestroyHandler) {
  TestHWNDMessageHandlerDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  // Enqueue HandleCloseAsync(), then mark the handler for deferred destruction
  // before the posted task runs. HandleCloseAsync() must safely no-op.
  ::SendMessage(handler->hwnd(), WM_CLOSE, 0, 0);
  handler->DestroyHandler();
  EXPECT_TRUE(weak_handler);
  EXPECT_TRUE(weak_handler->delete_pending_);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_handler; }));
  EXPECT_EQ(0, delegate.close_count());
  EXPECT_FALSE(weak_handler);
}

TEST_F(HWNDMessageHandlerTest, DeferredDestructionDuringSetFullscreen) {
  TestHWNDMessageHandlerDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  bool mark_fullscreen_called = false;
  auto fake_taskbar_list = Microsoft::WRL::Make<FakeTaskbarList2>();
  fake_taskbar_list->set_mark_fullscreen_callback(
      base::BindLambdaForTesting([&]() {
        mark_fullscreen_called = true;
        handler->CloseNow();
        handler->DestroyHandler();
        // Pump posted tasks as a native modal loop during MarkFullscreenWindow
        // can, causing DeleteIfStackUnwound() to delete `handler` while
        // SetFullscreen() is still on the stack.
        base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        run_loop.Run();
        EXPECT_FALSE(weak_handler);
      }));
  handler->fullscreen_handler()->set_task_bar_list_for_testing(
      fake_taskbar_list);

  handler->SetFullscreen(true, display::kInvalidDisplayId);
  EXPECT_TRUE(mark_fullscreen_called);
  EXPECT_FALSE(weak_handler);
}

TEST_F(HWNDMessageHandlerTest, DeferredDestructionDuringShowFullscreen) {
  TestHWNDMessageHandlerDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  bool mark_fullscreen_called = false;
  auto fake_taskbar_list = Microsoft::WRL::Make<FakeTaskbarList2>();
  fake_taskbar_list->set_mark_fullscreen_callback(
      base::BindLambdaForTesting([&]() {
        mark_fullscreen_called = true;
        handler->CloseNow();
        handler->DestroyHandler();
        base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        run_loop.Run();
        EXPECT_FALSE(weak_handler);
      }));
  handler->fullscreen_handler()->set_task_bar_list_for_testing(
      fake_taskbar_list);

  handler->Show(ui::mojom::WindowShowState::kFullscreen, gfx::Rect());
  EXPECT_TRUE(mark_fullscreen_called);
  EXPECT_FALSE(weak_handler);
}

TEST_F(HWNDMessageHandlerTest,
       DeferredDestructionDuringMaximizeFromFullscreen) {
  TestHWNDMessageHandlerDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  auto fake_taskbar_list = Microsoft::WRL::Make<FakeTaskbarList2>();
  handler->fullscreen_handler()->set_task_bar_list_for_testing(
      fake_taskbar_list);
  handler->SetFullscreen(true, display::kInvalidDisplayId);
  ASSERT_TRUE(handler->IsFullscreen());

  bool mark_fullscreen_called = false;
  fake_taskbar_list->set_mark_fullscreen_callback(
      base::BindLambdaForTesting([&]() {
        mark_fullscreen_called = true;
        handler->CloseNow();
        handler->DestroyHandler();
        base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        run_loop.Run();
        EXPECT_FALSE(weak_handler);
      }));

  handler->Maximize();
  EXPECT_TRUE(mark_fullscreen_called);
  EXPECT_FALSE(weak_handler);
}

// Regression test for https://crbug.com/535706244.
// Verifies that a re-entrant modal WM_SYSCOMMAND (such as SC_MOVE sent while
// the UI thread is inside an active Chromium task) does not synchronously enter
// DefWindowProc's modal loop or re-enable nested application task execution,
// and is instead deferred until the active task unwinds.
TEST_F(HWNDMessageHandlerTest, DeferredModalSysCommandDuringApplicationTask) {
  class SysCommandTestDelegate : public ActivatableHWNDMessageHandlerDelegate {
   public:
    bool CanResize() const override { return true; }
    bool CanMaximize() const override { return true; }
    bool CanMinimize() const override { return true; }

    void HandleBeginWMSizeMove() override {
      ++begin_size_move_count_;
      if (begin_size_move_callback_) {
        std::move(begin_size_move_callback_).Run();
      }
    }

    void HandleEndWMSizeMove() override {
      ++end_size_move_count_;
      if (end_size_move_callback_) {
        std::move(end_size_move_callback_).Run();
      }
    }

    int begin_size_move_count() const { return begin_size_move_count_; }
    int end_size_move_count() const { return end_size_move_count_; }
    void set_begin_size_move_callback(base::OnceClosure callback) {
      begin_size_move_callback_ = std::move(callback);
    }
    void set_end_size_move_callback(base::OnceClosure callback) {
      end_size_move_callback_ = std::move(callback);
    }

   private:
    int begin_size_move_count_ = 0;
    int end_size_move_count_ = 0;
    base::OnceClosure begin_size_move_callback_;
    base::OnceClosure end_size_move_callback_;
  };

  SysCommandTestDelegate delegate;
  std::unique_ptr<HWNDMessageHandler> handler(
      HWNDMessageHandler::Create(&delegate, "test"));
  ASSERT_TRUE(handler);
  handler->set_window_style(WS_OVERLAPPEDWINDOW);
  handler->Init(nullptr, gfx::Rect(0, 0, 200, 200));
  ASSERT_TRUE(handler->hwnd());
  handler->Show(ui::mojom::WindowShowState::kNormal, gfx::Rect());
  EnsureForeground(handler->hwnd());

  bool outer_task_finished = false;
  bool canary_ran = false;
  bool tasks_allowed_in_deferred_move_loop = false;
  bool nested_task_ran_in_move_loop = false;

  base::RunLoop run_loop;
  delegate.set_begin_size_move_callback(base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(outer_task_finished);
    EXPECT_TRUE(canary_ran);
    tasks_allowed_in_deferred_move_loop =
        base::CurrentThread::Get()->ApplicationTasksAllowedInNativeNestedLoop();
    // Post a task to exit the modal move loop. This verifies both that
    // application tasks still pump inside the legitimate deferred move loop,
    // and that if SC_MOVE were ever entered synchronously underneath the outer
    // task, any earlier queued task (such as `canary`) would run re-entrantly
    // before this exit task.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          nested_task_ran_in_move_loop = true;
          ::PostMessage(handler->hwnd(), WM_CANCELMODE, 0, 0);
        }));
  }));
  delegate.set_end_size_move_callback(run_loop.QuitClosure());

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        ASSERT_FALSE(base::CurrentThread::Get()
                         ->ApplicationTasksAllowedInNativeNestedLoop());

        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindLambdaForTesting([&]() { canary_ran = true; }));

        // Simulate a cross-process/cross-thread SendMessage(WM_SYSCOMMAND,
        // SC_MOVE) dispatched while this Chromium task is on the stack.
        ::SendMessage(handler->hwnd(), WM_SYSCOMMAND, SC_MOVE, 0);

        EXPECT_FALSE(canary_ran);
        EXPECT_EQ(0, delegate.begin_size_move_count());
        EXPECT_FALSE(base::CurrentThread::Get()
                         ->ApplicationTasksAllowedInNativeNestedLoop());
        outer_task_finished = true;
      }));

  run_loop.Run();

  EXPECT_TRUE(outer_task_finished);
  EXPECT_TRUE(canary_ran);
  EXPECT_EQ(1, delegate.begin_size_move_count());
  EXPECT_EQ(1, delegate.end_size_move_count());
  EXPECT_TRUE(tasks_allowed_in_deferred_move_loop);
  EXPECT_TRUE(nested_task_ran_in_move_loop);

  handler->CloseNow();
  base::RunLoop().RunUntilIdle();
}

// Verifies that modal WM_SYSCOMMANDs deferred during an active Chromium task
// coalesce and safely no-op if the handler is destroyed before the deferred
// task runs.
TEST_F(HWNDMessageHandlerTest, DeferredModalSysCommandAfterDestroyHandler) {
  class SizeMoveCountingDelegate
      : public ActivatableHWNDMessageHandlerDelegate {
   public:
    void HandleBeginWMSizeMove() override { ++begin_size_move_count_; }
    int begin_size_move_count() const { return begin_size_move_count_; }

   private:
    int begin_size_move_count_ = 0;
  };

  SizeMoveCountingDelegate delegate;
  HWNDMessageHandler* handler =
      HWNDMessageHandler::Create(&delegate, "test").release();
  ASSERT_TRUE(handler);
  handler->set_window_style(WS_OVERLAPPEDWINDOW);
  handler->Init(nullptr, gfx::Rect(0, 0, 200, 200));
  ASSERT_TRUE(handler->hwnd());
  handler->Show(ui::mojom::WindowShowState::kNormal, gfx::Rect());

  base::WeakPtr<HWNDMessageHandler> weak_handler = handler->GetWeakPtr();
  ASSERT_TRUE(weak_handler);

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        ASSERT_FALSE(base::CurrentThread::Get()
                         ->ApplicationTasksAllowedInNativeNestedLoop());
        ::SendMessage(handler->hwnd(), WM_SYSCOMMAND, SC_MOVE, 0);
        ::SendMessage(handler->hwnd(), WM_SYSCOMMAND, SC_SIZE, 0);
        handler->CloseNow();
        handler->DestroyHandler();
      }));

  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_handler; }));
  EXPECT_EQ(0, delegate.begin_size_move_count());
  EXPECT_FALSE(weak_handler);
}

// Verifies that non-modal WM_SYSCOMMANDs (such as SC_MAXIMIZE from Maximize())
// still run synchronously inside an active Chromium task without enabling
// nested application task execution.
TEST_F(HWNDMessageHandlerTest,
       NonModalSysCommandRunsSynchronouslyWithoutEnablingNestedTasks) {
  class MaximizeTestDelegate : public ActivatableHWNDMessageHandlerDelegate {
   public:
    bool CanResize() const override { return true; }
    bool CanMaximize() const override { return true; }
    bool CanMinimize() const override { return true; }

    void PostHandleMSG(UINT message, WPARAM w_param, LPARAM l_param) override {
      if (message == WM_SIZE && w_param == SIZE_MAXIMIZED) {
        saw_maximized_size_ = true;
        tasks_allowed_during_maximize_ =
            base::CurrentThread::Get()
                ->ApplicationTasksAllowedInNativeNestedLoop();
      }
    }

    bool saw_maximized_size() const { return saw_maximized_size_; }
    bool tasks_allowed_during_maximize() const {
      return tasks_allowed_during_maximize_;
    }

   private:
    bool saw_maximized_size_ = false;
    bool tasks_allowed_during_maximize_ = true;
  };

  MaximizeTestDelegate delegate;
  std::unique_ptr<HWNDMessageHandler> handler(
      HWNDMessageHandler::Create(&delegate, "test"));
  ASSERT_TRUE(handler);
  handler->set_window_style(WS_OVERLAPPEDWINDOW);
  handler->Init(nullptr, gfx::Rect(0, 0, 200, 200));
  ASSERT_TRUE(handler->hwnd());
  handler->Show(ui::mojom::WindowShowState::kNormal, gfx::Rect());
  ASSERT_FALSE(handler->IsMaximized());

  bool canary_ran = false;
  bool task_ran = false;
  base::RunLoop run_loop;

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        ASSERT_FALSE(base::CurrentThread::Get()
                         ->ApplicationTasksAllowedInNativeNestedLoop());

        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&]() {
              canary_ran = true;
              run_loop.Quit();
            }));

        handler->Maximize();

        EXPECT_TRUE(handler->IsMaximized());
        EXPECT_TRUE(delegate.saw_maximized_size());
        EXPECT_FALSE(delegate.tasks_allowed_during_maximize());
        EXPECT_FALSE(canary_ran);
        EXPECT_FALSE(base::CurrentThread::Get()
                         ->ApplicationTasksAllowedInNativeNestedLoop());
        task_ran = true;
      }));

  run_loop.Run();

  EXPECT_TRUE(task_ran);
  EXPECT_TRUE(canary_ran);

  handler->CloseNow();
}

class HWNDMessageHandlerSkipRedundantWindowActivationTest
    : public HWNDMessageHandlerTest,
      public testing::WithParamInterface<bool> {
 protected:
  HWNDMessageHandlerSkipRedundantWindowActivationTest() {
    feature_list_.InitWithFeatureState(features::kSkipRedundantWindowActivation,
                                       skip_redundant_window_activation());
  }

  static bool skip_redundant_window_activation() { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         HWNDMessageHandlerSkipRedundantWindowActivationTest,
                         testing::Bool(),
                         [](const auto& info) {
                           return info.param ? "Enabled" : "Disabled";
                         });

// Verifies that Activate() on an active owned window raises its owner, when
// another window is between them in the z-order.
TEST_P(HWNDMessageHandlerSkipRedundantWindowActivationTest,
       ActivateOwnedWindowRaisesOwner) {
  ActivatableHWNDMessageHandlerDelegate owner_delegate;
  ScopedHWNDMessageHandler owner = CreateTestHandler(&owner_delegate, "owner");
  owner->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  owner->Show(ui::mojom::WindowShowState::kNormal, gfx::Rect());

  ActivatableHWNDMessageHandlerDelegate owned_delegate;
  ScopedHWNDMessageHandler owned = CreateTestHandler(&owned_delegate, "owned");
  owned->set_window_style(WS_POPUP);
  owned->Init(owner->hwnd(), gfx::Rect(0, 0, 50, 50));
  owned->Show(ui::mojom::WindowShowState::kNormal, gfx::Rect());
  EnsureForeground(owned->hwnd());
  ASSERT_TRUE(owned->IsActive());
  ASSERT_EQ(::GetForegroundWindow(), owned->hwnd());

  // Insert an unrelated window between the owned window and its owner.
  ActivatableHWNDMessageHandlerDelegate other_delegate;
  ScopedHWNDMessageHandler other = CreateTestHandler(&other_delegate, "other");
  other->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ::ShowWindow(other->hwnd(), SW_SHOWNOACTIVATE);
  ::SetWindowPos(other->hwnd(), owned->hwnd(), 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  ASSERT_TRUE(owned->IsActive());
  ASSERT_EQ(::GetForegroundWindow(), owned->hwnd());
  ASSERT_TRUE(IsWindowAbove(owned->hwnd(), other->hwnd()));
  ASSERT_TRUE(IsWindowAbove(other->hwnd(), owner->hwnd()));

  // Activate the owned window. Expect it to stay active and its owner to be
  // raised above the other window, while staying below the owned window.
  owned->Activate();
  EXPECT_TRUE(owned->IsActive());
  EXPECT_TRUE(IsWindowAbove(owned->hwnd(), owner->hwnd()));
  EXPECT_TRUE(IsWindowAbove(owner->hwnd(), other->hwnd()));

  other->CloseNow();
  owned->CloseNow();
  owner->CloseNow();
}

// Verifies that Activate() skips SetWindowPos() when the unminimized, unowned
// window is already the active foreground window at the top of its z-order
// band, and still calls SetWindowPos() otherwise.
TEST_P(HWNDMessageHandlerSkipRedundantWindowActivationTest,
       SkipRedundantWindowActivation) {
  class WindowPosChangingCountingDelegate
      : public ActivatableHWNDMessageHandlerDelegate {
   public:
    // ActivatableHWNDMessageHandlerDelegate:
    bool PreHandleMSG(UINT message,
                      WPARAM w_param,
                      LPARAM l_param,
                      LRESULT* result) override {
      if (message == WM_WINDOWPOSCHANGING) {
        ++window_pos_changing_count_;
      }
      return false;
    }

    int window_pos_changing_count() const { return window_pos_changing_count_; }
    void reset_window_pos_changing_count() { window_pos_changing_count_ = 0; }

   private:
    int window_pos_changing_count_ = 0;
  };

  // Create and show `handler` as the active foreground window.
  WindowPosChangingCountingDelegate delegate;
  ScopedHWNDMessageHandler handler = CreateTestHandler(&delegate, "test");
  ASSERT_TRUE(handler);
  handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(handler->hwnd());
  handler->Show(ui::mojom::WindowShowState::kNormal, gfx::Rect());
  EnsureForeground(handler->hwnd());
  ASSERT_FALSE(handler->IsMinimized());
  ASSERT_TRUE(handler->IsActive());
  ASSERT_EQ(::GetForegroundWindow(), handler->hwnd());

  // Activate() on an already active, unminimized foreground window calls
  // SetWindowPos(), which sends WM_WINDOWPOSCHANGING, unless the feature is
  // enabled.
  delegate.reset_window_pos_changing_count();
  handler->Activate();
  EXPECT_EQ(delegate.window_pos_changing_count(),
            skip_redundant_window_activation() ? 0 : 1);

  // Create and activate `other_handler` in the foreground.
  ActivatableHWNDMessageHandlerDelegate other_delegate;
  ScopedHWNDMessageHandler other_handler =
      CreateTestHandler(&other_delegate, "other");
  ASSERT_TRUE(other_handler);
  other_handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  other_handler->Show(ui::mojom::WindowShowState::kNormal, gfx::Rect());
  EnsureForeground(other_handler->hwnd());
  ASSERT_FALSE(handler->IsActive());
  ASSERT_EQ(::GetForegroundWindow(), other_handler->hwnd());

  // When another window is active in the foreground, Activate() must call
  // SetWindowPos() and bring `handler` to the foreground.
  delegate.reset_window_pos_changing_count();
  handler->Activate();
  EXPECT_GT(delegate.window_pos_changing_count(), 0);
  EXPECT_TRUE(handler->IsActive());
  EXPECT_EQ(::GetForegroundWindow(), handler->hwnd());
  other_handler->CloseNow();

  // Raise `inactive_handler` above `handler` without taking activation.
  ActivatableHWNDMessageHandlerDelegate inactive_delegate;
  ScopedHWNDMessageHandler inactive_handler =
      CreateTestHandler(&inactive_delegate, "inactive");
  ASSERT_TRUE(inactive_handler);
  inactive_handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
  ::ShowWindow(inactive_handler->hwnd(), SW_SHOWNOACTIVATE);
  ::SetWindowPos(inactive_handler->hwnd(), HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  ASSERT_TRUE(handler->IsActive());
  ASSERT_EQ(::GetForegroundWindow(), handler->hwnd());
  ASSERT_TRUE(IsWindowAbove(inactive_handler->hwnd(), handler->hwnd()));

  // When another visible window is above `handler`, Activate() must call
  // SetWindowPos() to raise `handler` back on top.
  delegate.reset_window_pos_changing_count();
  handler->Activate();
  EXPECT_GT(delegate.window_pos_changing_count(), 0);
  EXPECT_TRUE(IsWindowAbove(handler->hwnd(), inactive_handler->hwnd()));
  inactive_handler->CloseNow();

  // Show a popup owned by `handler` above it without taking activation.
  TestHWNDMessageHandlerDelegate owned_delegate;
  ScopedHWNDMessageHandler owned_handler =
      CreateTestHandler(&owned_delegate, "owned");
  ASSERT_TRUE(owned_handler);
  owned_handler->set_window_style(WS_POPUP);
  owned_handler->Init(handler->hwnd(), gfx::Rect(0, 0, 50, 50));
  ::ShowWindow(owned_handler->hwnd(), SW_SHOWNOACTIVATE);
  ASSERT_TRUE(handler->IsActive());
  ASSERT_TRUE(IsWindowAbove(owned_handler->hwnd(), handler->hwnd()));

  // Visible windows owned by `handler` stay above it, so they don't prevent
  // skipping SetWindowPos().
  delegate.reset_window_pos_changing_count();
  handler->Activate();
  EXPECT_EQ(delegate.window_pos_changing_count(),
            skip_redundant_window_activation() ? 0 : 1);
  owned_handler->CloseNow();

  // When minimized, Activate() must restore and activate `handler`.
  handler->Minimize();
  ASSERT_TRUE(handler->IsMinimized());
  delegate.reset_window_pos_changing_count();
  handler->Activate();
  EXPECT_GT(delegate.window_pos_changing_count(), 0);
  EXPECT_FALSE(handler->IsMinimized());
  EXPECT_TRUE(handler->IsActive());

  handler->CloseNow();
}

TEST_F(HWNDMessageHandlerTest, SeedsInitialDwmFrameInsets) {
  class FramedDelegate : public TestHWNDMessageHandlerDelegate {
   public:
    bool HasFrame() const override { return true; }
    bool GetDwmFrameInsetsInPixels(gfx::Insets* insets) const override {
      *insets = dwm_insets;
      return true;
    }
    gfx::Insets dwm_insets;
  };
  auto init = [](HWNDMessageHandlerDelegate* delegate,
                 bool translucent = false) {
    ScopedHWNDMessageHandler handler = CreateTestHandler(delegate, "test");
    handler->set_is_translucent(translucent);
    handler->Init(nullptr, gfx::Rect(0, 0, 100, 100));
    return handler;
  };
  for (bool enabled : {false, true}) {
    SCOPED_TRACE(enabled ? "Enabled" : "Disabled");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(
        features::kSkipRedundantInitialDwmFrameExtension, enabled);

    // Framed non-translucent windows requesting empty insets during Init()
    // (matching BrowserDesktopWindowTreeHostWin) skip the initial DWM call when
    // enabled, while still applying subsequent non-empty updates.
    FramedDelegate framed_delegate;
    ScopedHWNDMessageHandler framed = init(&framed_delegate);
    const size_t expected_initial_calls = enabled ? 0u : 1u;
    EXPECT_EQ(framed->dwm_extend_frame_call_count_for_testing(),
              expected_initial_calls);
    EXPECT_EQ(framed->last_dwm_frame_insets_for_testing(), gfx::Insets());
    framed->SendFrameChanged();
    EXPECT_EQ(framed->dwm_extend_frame_call_count_for_testing(),
              expected_initial_calls);
    framed_delegate.dwm_insets = gfx::Insets::TLBR(10, 0, 0, 0);
    framed->SendFrameChanged();
    EXPECT_EQ(framed->dwm_extend_frame_call_count_for_testing(),
              expected_initial_calls + 1u);
    EXPECT_EQ(framed->last_dwm_frame_insets_for_testing(),
              framed_delegate.dwm_insets);
    framed->CloseNow();

    // Frameless and translucent windows retain their existing DWM calls.
    TestHWNDMessageHandlerDelegate delegate;
    for (bool translucent : {true, false}) {
      ScopedHWNDMessageHandler handler = init(&delegate, translucent);
      EXPECT_EQ(handler->dwm_extend_frame_call_count_for_testing(), 1u);
      EXPECT_EQ(handler->last_dwm_frame_insets_for_testing(),
                translucent ? std::nullopt
                            : std::optional(gfx::Insets::TLBR(1, 0, 0, 0)));
      handler->CloseNow();
    }
  }
}

}  // namespace views
