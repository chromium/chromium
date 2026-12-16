// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/desktop_aura/desktop_window_tree_host_win.h"

#include <windows.h>

#include <oleacc.h>
#include <wrl/client.h>

#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/win/windows_version.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/accessibility/platform/ax_fragment_root_win.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/accessibility/platform/ax_platform_node_win.h"
#include "ui/accessibility/platform/ax_system_caret_win.h"
#include "ui/aura/client/cursor_client.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/drag_drop_client_observer.h"
#include "ui/aura/env.h"
#include "ui/aura/env_input_state_controller.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_targeter.h"
#include "ui/aura/window_tree_host.h"
#include "ui/aura/window_tree_host_observer.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-shared.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_types.h"
#include "ui/compositor/compositor.h"
#include "ui/display/display.h"
#include "ui/display/display_switches.h"
#include "ui/display/screen.h"
#include "ui/display/win/screen_win.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/pointer_details.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/test/test_event_handler.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/display_color_spaces.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/desktop_window_tree_host_win_test_api.h"
#include "ui/views/test/test_views.h"
#include "ui/views/test/test_views_delegate.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/views_delegate.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/desktop_aura/desktop_drag_drop_client_win.h"
#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/win/hwnd_message_handler.h"

namespace views {
namespace test {

using DesktopWindowTreeHostWinTest = DesktopWidgetTest;

TEST_F(DesktopWindowTreeHostWinTest, DebuggingId) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  constexpr char kDebuggingName[] = "test-debugging-id";
  params.name = kDebuggingName;
  widget.Init(std::move(params));
  DesktopWindowTreeHostWin* desktop_window_tree_host =
      static_cast<DesktopWindowTreeHostWin*>(
          widget.GetNativeWindow()->GetHost());
  EXPECT_EQ(std::string(kDebuggingName),
            DesktopWindowTreeHostWinTestApi(desktop_window_tree_host)
                .GetHwndMessageHandler()
                ->debugging_id());
}

TEST_F(DesktopWindowTreeHostWinTest, RedundantSetCapture) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget.Init(std::move(params));
  widget.Show();

  HWNDMessageHandler* handler =
      DesktopWindowTreeHostWinTestApi(static_cast<DesktopWindowTreeHostWin*>(
                                          widget.GetNativeWindow()->GetHost()))
          .GetHwndMessageHandler();

  handler->SetCapture();
  EXPECT_TRUE(handler->HasCapture());

  // Second set capture should no-op. Should not crash.
  handler->SetCapture();
  EXPECT_TRUE(handler->HasCapture());

  handler->ReleaseCapture();
  EXPECT_FALSE(handler->HasCapture());
}

// Verifies that the latched mouse_pressed_handler_ is cleared when the move
// loop ends, even though the loop swallows the WM_LBUTTONUP that would
// normally clear it.
TEST_F(DesktopWindowTreeHostWinTest, RunMoveLoopClearsMousePressedHandler) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  widget.Init(std::move(params));
  widget.Show();

  aura::Window* window = widget.GetNativeWindow();
  aura::WindowEventDispatcher* dispatcher = window->GetHost()->dispatcher();

  ui::test::EventGenerator generator(window->GetRootWindow());
  generator.MoveMouseTo(window->GetBoundsInScreen().CenterPoint());
  generator.PressLeftButton();
  ASSERT_TRUE(dispatcher->mouse_pressed_handler());

  // No matching release: that is what the move loop does to the WM_LBUTTONUP.
  // Without real mouse input the loop can exit before pumping this task, so
  // bind weakly -- it may run after `widget` is gone.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindLambdaForTesting([weak_widget = widget.GetWeakPtr()]() {
        if (weak_widget) {
          weak_widget->EndMoveLoop();
        }
      }));
  widget.RunMoveLoop(gfx::Vector2d(), Widget::MoveLoopSource::kMouse,
                     Widget::MoveLoopEscapeBehavior::kDontHide);

  // Without this the expectation below would also pass if the loop had
  // destroyed the host, taking the latch with it.
  ASSERT_TRUE(widget.GetNativeWindow());
  ASSERT_EQ(dispatcher, widget.GetNativeWindow()->GetHost()->dispatcher());

  EXPECT_FALSE(dispatcher->mouse_pressed_handler());
}

// Verifies that SetBounds() and SetSize() take effect immediately after
// exiting fullscreen or restoring from maximized, without waiting for the
// posted StopIgnoringPosChanges() task to run.
TEST_F(DesktopWindowTreeHostWinTest, SetBoundsAfterFullscreenOrMaximize) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  widget.Init(std::move(params));
  widget.Show();

  HWNDMessageHandler* handler =
      DesktopWindowTreeHostWinTestApi(static_cast<DesktopWindowTreeHostWin*>(
                                          widget.GetNativeWindow()->GetHost()))
          .GetHwndMessageHandler();
  EXPECT_FALSE(handler->ignore_window_pos_changes_for_testing());

  widget.SetFullscreen(true);
  ASSERT_TRUE(widget.IsFullscreen());
  EXPECT_TRUE(handler->ignore_window_pos_changes_for_testing());
  widget.SetFullscreen(false);
  ASSERT_FALSE(widget.IsFullscreen());
  EXPECT_FALSE(handler->ignore_window_pos_changes_for_testing());

  // SetBounds() immediately after exiting fullscreen should not be ignored.
  const gfx::Rect bounds_after_fullscreen(120, 120, 250, 250);
  widget.SetBounds(bounds_after_fullscreen);
  EXPECT_EQ(bounds_after_fullscreen, widget.GetWindowBoundsInScreen());

  widget.Maximize();
  ASSERT_TRUE(widget.IsMaximized());
  EXPECT_TRUE(handler->ignore_window_pos_changes_for_testing());
  widget.Restore();
  ASSERT_FALSE(widget.IsMaximized());
  EXPECT_FALSE(handler->ignore_window_pos_changes_for_testing());

  // SetBounds() immediately after restoring from maximized should not be
  // ignored.
  const gfx::Rect bounds_after_maximize(140, 140, 300, 300);
  widget.SetBounds(bounds_after_maximize);
  EXPECT_EQ(bounds_after_maximize, widget.GetWindowBoundsInScreen());

  widget.SetFullscreen(true);
  ASSERT_TRUE(widget.IsFullscreen());
  EXPECT_TRUE(handler->ignore_window_pos_changes_for_testing());
  widget.SetFullscreen(false);
  ASSERT_FALSE(widget.IsFullscreen());
  EXPECT_FALSE(handler->ignore_window_pos_changes_for_testing());

  // SetSize() immediately after exiting fullscreen should not be ignored.
  const gfx::Size size_after_fullscreen(350, 350);
  widget.SetSize(size_after_fullscreen);
  EXPECT_EQ(size_after_fullscreen, widget.GetWindowBoundsInScreen().size());

  // Restoring from maximized via the OS (bypassing HWNDMessageHandler::Restore,
  // e.g. a title-bar double-click) leaves `ignore_window_pos_changes_` true on
  // entry to SetBounds() and SetSize().
  HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  widget.Maximize();
  ASSERT_TRUE(widget.IsMaximized());
  EXPECT_TRUE(handler->ignore_window_pos_changes_for_testing());
  ::ShowWindow(hwnd, SW_RESTORE);
  ASSERT_FALSE(widget.IsMaximized());
  EXPECT_TRUE(handler->ignore_window_pos_changes_for_testing());

  const gfx::Rect bounds_after_os_restore(160, 160, 280, 280);
  widget.SetBounds(bounds_after_os_restore);
  EXPECT_FALSE(handler->ignore_window_pos_changes_for_testing());
  EXPECT_EQ(bounds_after_os_restore, widget.GetWindowBoundsInScreen());

  widget.Maximize();
  ASSERT_TRUE(widget.IsMaximized());
  EXPECT_TRUE(handler->ignore_window_pos_changes_for_testing());
  ::ShowWindow(hwnd, SW_RESTORE);
  ASSERT_FALSE(widget.IsMaximized());
  EXPECT_TRUE(handler->ignore_window_pos_changes_for_testing());

  const gfx::Size size_after_os_restore(320, 320);
  widget.SetSize(size_after_os_restore);
  EXPECT_FALSE(handler->ignore_window_pos_changes_for_testing());
  EXPECT_EQ(size_after_os_restore, widget.GetWindowBoundsInScreen().size());
}

TEST_F(DesktopWindowTreeHostWinTest, SetAllowScreenshots) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget.Init(std::move(params));

  DesktopWindowTreeHostWin* host = static_cast<DesktopWindowTreeHostWin*>(
      widget.GetNativeWindow()->GetHost());
  DesktopWindowTreeHostWinTestApi host_api(host);

  // Set not allow screenshots.
  widget.SetAllowScreenshots(false);

  // The logical state updates immediately.
  EXPECT_FALSE(widget.AreScreenshotsAllowed());

  // But the OS affinity will not be set because the widget is not shown.
  DWORD affinity;
  HWND hwnd = host_api.GetHWND();
  EXPECT_TRUE(::GetWindowDisplayAffinity(hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);

  // Show the widget and the OS display affinity should be updated.
  widget.Show();
  EXPECT_TRUE(::GetWindowDisplayAffinity(hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_MONITOR), affinity);

  // Toggling while showing should take effect immediately at the OS level.
  widget.SetAllowScreenshots(true);
  EXPECT_TRUE(widget.AreScreenshotsAllowed());
  EXPECT_TRUE(::GetWindowDisplayAffinity(hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);
}

TEST_F(DesktopWindowTreeHostWinTest, SetExcludeFromScreenCapture) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget.Init(std::move(params));

  DesktopWindowTreeHostWin* host = static_cast<DesktopWindowTreeHostWin*>(
      widget.GetNativeWindow()->GetHost());
  DesktopWindowTreeHostWinTestApi host_api(host);

  // Force simulation of local session so the test behaves consistently
  // regardless of whether the build/test host is a remote session VM.
  host_api.SetRemoteSessionForTesting(false);

  // Set exclude from screen capture.
  widget.SetExcludeFromScreenCapture(true);

  // It will not be set because the widget is not shown.
  DWORD affinity;
  HWND hwnd = host_api.GetHWND();
  EXPECT_TRUE(::GetWindowDisplayAffinity(hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);

  // Show the widget and should update the display affinity.
  widget.Show();
  EXPECT_TRUE(::GetWindowDisplayAffinity(hwnd, &affinity));
  if (base::win::GetVersion() >= base::win::Version::WIN10_20H1) {
    EXPECT_EQ(static_cast<DWORD>(WDA_EXCLUDEFROMCAPTURE), affinity);
  } else {
    EXPECT_EQ(static_cast<DWORD>(WDA_MONITOR), affinity);
  }

  // Toggling while showing should take effect immediately.
  widget.SetExcludeFromScreenCapture(false);
  EXPECT_TRUE(::GetWindowDisplayAffinity(hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);
}

struct RemoteSessionExclusionTestParams {
  bool is_remote;
  bool feature_enabled;
  bool expect_exclusion;
};

class DesktopWindowTreeHostWinRemoteSessionTest
    : public DesktopWindowTreeHostWinTest,
      public ::testing::WithParamInterface<RemoteSessionExclusionTestParams> {
 public:
  DesktopWindowTreeHostWinRemoteSessionTest() = default;
};

TEST_P(DesktopWindowTreeHostWinRemoteSessionTest, UpdateDisplayAffinity) {
  const RemoteSessionExclusionTestParams& test_params = GetParam();
  base::HistogramTester histogram_tester;

  ::base::test::ScopedFeatureList scoped_feature_list;
  if (test_params.feature_enabled) {
    scoped_feature_list.InitAndEnableFeature(
        views::features::kAllowWindowCaptureExclusionInRemoteSessions);
  } else {
    scoped_feature_list.InitAndDisableFeature(
        views::features::kAllowWindowCaptureExclusionInRemoteSessions);
  }

  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget.Init(std::move(params));

  DesktopWindowTreeHostWin* host = static_cast<DesktopWindowTreeHostWin*>(
      widget.GetNativeWindow()->GetHost());
  DesktopWindowTreeHostWinTestApi host_api(host);

  // Configure simulated remote session state before setting capture exclusion
  // and showing.
  host_api.SetRemoteSessionForTesting(test_params.is_remote);
  widget.SetExcludeFromScreenCapture(true);
  widget.Show();

  DWORD affinity;
  HWND hwnd = host_api.GetHWND();
  EXPECT_TRUE(::GetWindowDisplayAffinity(hwnd, &affinity));

  const auto expected_bucket =
      test_params.expect_exclusion
          ? DesktopWindowTreeHostWin::DisplayAffinityResult::kSuccess
          : DesktopWindowTreeHostWin::DisplayAffinityResult::
                kSkippedRemoteSession;
  constexpr char kHistogram[] =
      "Media.DocumentPictureInPicture.Win.DisplayAffinityResult";
  histogram_tester.ExpectUniqueSample(kHistogram, expected_bucket, 1);

  if (test_params.expect_exclusion) {
    if (base::win::GetVersion() >= base::win::Version::WIN10_20H1) {
      EXPECT_EQ(static_cast<DWORD>(WDA_EXCLUDEFROMCAPTURE), affinity);
    } else {
      EXPECT_EQ(static_cast<DWORD>(WDA_MONITOR), affinity);
    }
  } else {
    EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);
  }

  // Hiding and showing again is the same activation and records nothing new.
  widget.Hide();
  widget.Show();
  histogram_tester.ExpectUniqueSample(kHistogram, expected_bucket, 1);

  // Turning exclusion off and on again on a visible widget is a new
  // activation.
  widget.SetExcludeFromScreenCapture(false);
  widget.SetExcludeFromScreenCapture(true);
  histogram_tester.ExpectUniqueSample(kHistogram, expected_bucket, 2);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DesktopWindowTreeHostWinRemoteSessionTest,
    ::testing::Values(
        // Remote active, feature disabled (default) -> Bypassed (affinity
        // WDA_NONE)
        RemoteSessionExclusionTestParams{/*is_remote=*/true,
                                         /*feature_enabled=*/false,
                                         /*expect_exclusion=*/false},
        // Remote active, feature enabled -> Exclusion allowed
        RemoteSessionExclusionTestParams{/*is_remote=*/true,
                                         /*feature_enabled=*/true,
                                         /*expect_exclusion=*/true},
        // Remote inactive, feature disabled -> Exclusion allowed
        RemoteSessionExclusionTestParams{/*is_remote=*/false,
                                         /*feature_enabled=*/false,
                                         /*expect_exclusion=*/true}));

class DesktopWindowTreeHostWinAccessibilityObjectTest
    : public DesktopWidgetTest {
 public:
  DesktopWindowTreeHostWinAccessibilityObjectTest() = default;

  DesktopWindowTreeHostWinAccessibilityObjectTest(
      const DesktopWindowTreeHostWinAccessibilityObjectTest&) = delete;
  DesktopWindowTreeHostWinAccessibilityObjectTest& operator=(
      const DesktopWindowTreeHostWinAccessibilityObjectTest&) = delete;

  ~DesktopWindowTreeHostWinAccessibilityObjectTest() override = default;

 protected:
  void CacheRootNode(const Widget& widget) {
    DesktopWindowTreeHostWinTestApi host(static_cast<DesktopWindowTreeHostWin*>(
        widget.GetNativeWindow()->GetHost()));
    host.GetNativeViewAccessible()->QueryInterface(IID_PPV_ARGS(&test_node_));
  }

  void CacheCaretNode(const Widget& widget) {
    DesktopWindowTreeHostWinTestApi host(static_cast<DesktopWindowTreeHostWin*>(
        widget.GetNativeWindow()->GetHost()));

    host.EnsureAXSystemCaretCreated();

    host.GetAXSystemCaret()->GetCaret()->QueryInterface(
        IID_PPV_ARGS(&test_node_));
  }

  Microsoft::WRL::ComPtr<ui::AXPlatformNodeWin> test_node_;
};

// This test validates that we do not leak the root accessibility object when
// handing it out.
TEST_F(DesktopWindowTreeHostWinAccessibilityObjectTest, RootDoesNotLeak) {
  {
    Widget widget;
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    widget.Init(std::move(params));
    widget.Show();

    // Cache a pointer to the object we return to Windows.
    CacheRootNode(widget);

    // Repeatedly call the public API to obtain an accessibility object. If our
    // code is leaking references, this will drive up the reference count.
    HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
    for (int i = 0; i < 10; i++) {
      Microsoft::WRL::ComPtr<IAccessible> root_accessible;
      EXPECT_HRESULT_SUCCEEDED(::AccessibleObjectFromWindow(
          hwnd, OBJID_CLIENT, IID_PPV_ARGS(&root_accessible)));
      EXPECT_NE(root_accessible.Get(), nullptr);
    }

    // Close the widget and destroy it by letting it go out of scope.
    widget.CloseNow();
  }

  // At this point our test reference should be the only one remaining.
  EXPECT_EQ(test_node_->ref_count_for_testing(), 1u);
}

// This test validates that we do not leak the caret accessibility object when
// handing it out.
TEST_F(DesktopWindowTreeHostWinAccessibilityObjectTest, CaretDoesNotLeak) {
  {
    Widget widget;
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    widget.Init(std::move(params));
    widget.Show();

    // Cache a pointer to the object we return to Windows.
    CacheCaretNode(widget);

    // Repeatedly call the public API to obtain an accessibility object. If our
    // code is leaking references, this will drive up the reference count.
    HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
    for (int i = 0; i < 10; i++) {
      Microsoft::WRL::ComPtr<IAccessible> caret_accessible;
      EXPECT_HRESULT_SUCCEEDED(::AccessibleObjectFromWindow(
          hwnd, OBJID_CARET, IID_PPV_ARGS(&caret_accessible)));
      EXPECT_NE(caret_accessible.Get(), nullptr);
    }

    // Close the widget and destroy it by letting it go out of scope.
    widget.CloseNow();
  }

  // At this point our test reference should be the only one remaining.
  EXPECT_EQ(test_node_->ref_count_for_testing(), 1u);
}

// This test validates that we do not leak the root accessibility object when
// handing it out (UIA mode).
TEST_F(DesktopWindowTreeHostWinAccessibilityObjectTest, UiaRootDoesNotLeak) {
  {
    Widget widget;
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    widget.Init(std::move(params));
    widget.Show();

    // Cache a pointer to the object we return to Windows.
    CacheRootNode(widget);

    // Repeatedly call the public API to obtain an accessibility object. If our
    // code is leaking references, this will drive up the reference count.
    Microsoft::WRL::ComPtr<IUIAutomation> uia;
    ASSERT_HRESULT_SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation, nullptr,
                                              CLSCTX_INPROC_SERVER,
                                              IID_IUIAutomation, &uia));
    HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
    for (int i = 0; i < 10; i++) {
      Microsoft::WRL::ComPtr<IUIAutomationElement> root_element;
      EXPECT_HRESULT_SUCCEEDED(uia->ElementFromHandle(hwnd, &root_element));
      EXPECT_NE(root_element.Get(), nullptr);

      // Raise an event on the root node. This will cause UIA to cache a pointer
      // to it.
      ::UiaRaiseStructureChangedEvent(test_node_.Get(),
                                      StructureChangeType_ChildrenInvalidated,
                                      nullptr, 0);
    }

    // Close the widget and destroy it by letting it go out of scope.
    widget.CloseNow();
  }

  // At this point our test reference should be the only one remaining.
  EXPECT_EQ(test_node_->ref_count_for_testing(), 1u);
}

TEST_F(DesktopWindowTreeHostWinTest, IsInNativeMoveResizeLoop) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  widget.Init(std::move(params));
  widget.Show();

  DesktopWindowTreeHostWin* host = static_cast<DesktopWindowTreeHostWin*>(
      widget.GetNativeWindow()->GetHost());
  EXPECT_FALSE(host->IsInNativeMoveResizeLoop());

  HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ::SendMessage(hwnd, WM_ENTERMENULOOP, FALSE, 0);
  EXPECT_TRUE(host->IsInNativeMoveResizeLoop());

  ::SendMessage(hwnd, WM_EXITMENULOOP, FALSE, 0);
  EXPECT_FALSE(host->IsInNativeMoveResizeLoop());
}

TEST_F(DesktopWindowTreeHostWinTest, IsInNativeMoveResizeLoopAcrossWindows) {
  Widget widget_a;
  widget_a.Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                             Widget::InitParams::TYPE_WINDOW));
  widget_a.Show();

  Widget widget_b;
  widget_b.Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                             Widget::InitParams::TYPE_WINDOW));
  widget_b.Show();

  DesktopWindowTreeHostWin* host_a = static_cast<DesktopWindowTreeHostWin*>(
      widget_a.GetNativeWindow()->GetHost());
  DesktopWindowTreeHostWin* host_b = static_cast<DesktopWindowTreeHostWin*>(
      widget_b.GetNativeWindow()->GetHost());
  EXPECT_FALSE(host_a->IsInNativeMoveResizeLoop());
  EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());

  // While one window is running a native menu loop, all hosts on the thread
  // should report that a modal loop is active.
  HWND hwnd_a = widget_a.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ::SendMessage(hwnd_a, WM_ENTERMENULOOP, FALSE, 0);
  EXPECT_TRUE(host_a->IsInNativeMoveResizeLoop());
  EXPECT_TRUE(host_b->IsInNativeMoveResizeLoop());

  ::SendMessage(hwnd_a, WM_EXITMENULOOP, FALSE, 0);
  EXPECT_FALSE(host_a->IsInNativeMoveResizeLoop());
  EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());
}

// The native size/move modal loop is already on the stack once WM_ENTERSIZEMOVE
// has been delivered, but no WM_SIZING/WM_MOVING arrives until the user moves
// the mouse. That loop pumps application tasks (including Mojo IPCs from
// renderers), so IsInNativeMoveResizeLoop() must already report true at
// WM_ENTERSIZEMOVE. Otherwise a task running in the gap sees false and can
// start an OS-level drag while the user is holding a resize border.
TEST_F(DesktopWindowTreeHostWinTest, IsInNativeMoveResizeLoopOnEnterSizeMove) {
  Widget widget;
  widget.Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                           Widget::InitParams::TYPE_WINDOW));
  widget.Show();

  DesktopWindowTreeHostWin* host = static_cast<DesktopWindowTreeHostWin*>(
      widget.GetNativeWindow()->GetHost());
  EXPECT_FALSE(host->IsInNativeMoveResizeLoop());

  HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();

  // The user has pressed the mouse on a resize border. Windows has entered the
  // modal loop, but the mouse has not moved yet.
  ::SendMessage(hwnd, WM_ENTERSIZEMOVE, 0, 0);
  EXPECT_TRUE(host->IsInNativeMoveResizeLoop());

  // The user now drags, producing the first WM_SIZING.
  RECT rect = {};
  ::GetWindowRect(hwnd, &rect);
  ::SendMessage(hwnd, WM_SIZING, WMSZ_RIGHT, reinterpret_cast<LPARAM>(&rect));
  EXPECT_TRUE(host->IsInNativeMoveResizeLoop());

  ::SendMessage(hwnd, WM_EXITSIZEMOVE, 0, 0);
  EXPECT_FALSE(host->IsInNativeMoveResizeLoop());
}

TEST_F(DesktopWindowTreeHostWinTest,
       MoveResizeLoopTrackingHandlesWindowDestroy) {
  auto create_window = [this]() {
    auto widget = std::make_unique<Widget>();
    widget->Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                              Widget::InitParams::TYPE_WINDOW));
    widget->Show();
    return widget;
  };
  auto get_hwnd = [](const Widget& widget) {
    return widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  };

  std::unique_ptr<Widget> widget_b = create_window();
  auto* host_b = static_cast<DesktopWindowTreeHostWin*>(
      widget_b->GetNativeWindow()->GetHost());
  HWND hwnd_b = get_hwnd(*widget_b);

  // Destroying the window currently inside a move/resize loop resets global
  // loop state even though `WM_EXITSIZEMOVE` is never delivered.
  {
    std::unique_ptr<Widget> widget_a = create_window();
    EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());
    EXPECT_FALSE(HWNDMessageHandler::IsInNativeMoveResizeLoop());
    ::SendMessage(get_hwnd(*widget_a), WM_ENTERSIZEMOVE, 0, 0);
    EXPECT_TRUE(host_b->IsInNativeMoveResizeLoop());
    EXPECT_TRUE(HWNDMessageHandler::IsInNativeMoveResizeLoop());
    widget_a->CloseNow();
    EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());
    EXPECT_FALSE(HWNDMessageHandler::IsInNativeMoveResizeLoop());
  }

  // Subsequent move/resize loops on another window still work, and destroying
  // an unrelated window while that modal loop is active keeps the loop reported
  // as active until `WM_EXITSIZEMOVE` arrives.
  ::SendMessage(hwnd_b, WM_ENTERSIZEMOVE, 0, 0);
  EXPECT_TRUE(host_b->IsInNativeMoveResizeLoop());
  EXPECT_TRUE(HWNDMessageHandler::IsInNativeMoveResizeLoop());
  create_window()->CloseNow();
  EXPECT_TRUE(host_b->IsInNativeMoveResizeLoop());
  EXPECT_TRUE(HWNDMessageHandler::IsInNativeMoveResizeLoop());
  ::SendMessage(hwnd_b, WM_EXITSIZEMOVE, 0, 0);
  EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());
  EXPECT_FALSE(HWNDMessageHandler::IsInNativeMoveResizeLoop());
}

TEST_F(DesktopWindowTreeHostWinTest, MenuLoopTrackingHandlesWindowDestroy) {
  auto create_window = [this]() {
    auto widget = std::make_unique<Widget>();
    widget->Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                              Widget::InitParams::TYPE_WINDOW));
    widget->Show();
    return widget;
  };
  auto get_hwnd = [](const Widget& widget) {
    return widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  };

  std::unique_ptr<Widget> widget_b = create_window();
  auto* host_b = static_cast<DesktopWindowTreeHostWin*>(
      widget_b->GetNativeWindow()->GetHost());
  HWND hwnd_b = get_hwnd(*widget_b);

  // Destroying the window currently inside a menu loop resets global loop state
  // even though `WM_EXITMENULOOP` is never delivered.
  {
    std::unique_ptr<Widget> widget_a = create_window();
    EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());
    EXPECT_FALSE(HWNDMessageHandler::IsInNativeMenuLoop());
    ::SendMessage(get_hwnd(*widget_a), WM_ENTERMENULOOP, 0, 0);
    EXPECT_TRUE(host_b->IsInNativeMoveResizeLoop());
    EXPECT_TRUE(HWNDMessageHandler::IsInNativeMenuLoop());
    widget_a->CloseNow();
    EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());
    EXPECT_FALSE(HWNDMessageHandler::IsInNativeMenuLoop());
  }

  // Subsequent menu loops on another window still work, and destroying an
  // unrelated window while that modal loop is active keeps the loop reported as
  // active until `WM_EXITMENULOOP` arrives.
  ::SendMessage(hwnd_b, WM_ENTERMENULOOP, 0, 0);
  EXPECT_TRUE(host_b->IsInNativeMoveResizeLoop());
  EXPECT_TRUE(HWNDMessageHandler::IsInNativeMenuLoop());
  create_window()->CloseNow();
  EXPECT_TRUE(host_b->IsInNativeMoveResizeLoop());
  EXPECT_TRUE(HWNDMessageHandler::IsInNativeMenuLoop());
  ::SendMessage(hwnd_b, WM_EXITMENULOOP, 0, 0);
  EXPECT_FALSE(host_b->IsInNativeMoveResizeLoop());
  EXPECT_FALSE(HWNDMessageHandler::IsInNativeMenuLoop());
}

namespace {

bool IsDataDragSuppressed() {
  return DesktopDragDropClientWin::IsDragInProgressOrSuppressedForTesting();
}

// Intercepts `SC_MOVE` on `hwnd` so a test can run deterministically inside
// `RunMoveLoop()` without entering a blocking native modal loop or firing
// `WM_ENTERSIZEMOVE`.
class ScopedSysCommandMoveHook {
 public:
  ScopedSysCommandMoveHook(HWND hwnd, base::OnceClosure on_move_command)
      : hwnd_(hwnd), on_move_command_(std::move(on_move_command)) {
    CHECK_EQ(instance_, nullptr);
    instance_ = this;
    original_wndproc_ = reinterpret_cast<WNDPROC>(::SetWindowLongPtr(
        hwnd_, GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(&ScopedSysCommandMoveHook::WndProc)));
  }

  ScopedSysCommandMoveHook(const ScopedSysCommandMoveHook&) = delete;
  ScopedSysCommandMoveHook& operator=(const ScopedSysCommandMoveHook&) = delete;

  ~ScopedSysCommandMoveHook() {
    if (::IsWindow(hwnd_) && original_wndproc_) {
      ::SetWindowLongPtr(hwnd_, GWLP_WNDPROC,
                         reinterpret_cast<LONG_PTR>(original_wndproc_));
    }
    instance_ = nullptr;
  }

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd,
                                  UINT message,
                                  WPARAM w_param,
                                  LPARAM l_param) {
    CHECK(instance_);
    if (hwnd == instance_->hwnd_ && message == WM_SYSCOMMAND &&
        w_param == (SC_MOVE | 0x0002)) {
      if (instance_->on_move_command_) {
        std::move(instance_->on_move_command_).Run();
      }
      return 0;
    }
    return ::CallWindowProc(instance_->original_wndproc_, hwnd, message,
                            w_param, l_param);
  }

  static inline ScopedSysCommandMoveHook* instance_ = nullptr;
  HWND hwnd_;
  base::OnceClosure on_move_command_;
  WNDPROC original_wndproc_ = nullptr;
};

}  // namespace

// A renderer-initiated data drag must be rejected, without ever reaching
// ::DoDragDrop, while a ScopedSuppressForWindowMove() scope is alive (e.g.
// while the user holds the mouse on a draggable region that has not yet crossed
// the window-drag threshold).
TEST_F(DesktopWindowTreeHostWinTest, RejectDragDuringWindowMoveSuppression) {
  Widget widget;
  widget.Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                           Widget::InitParams::TYPE_WINDOW));
  widget.Show();

  aura::Window* root_window = widget.GetNativeWindow()->GetRootWindow();
  aura::client::DragDropClient* client =
      aura::client::GetDragDropClient(root_window);
  ASSERT_TRUE(client);

  struct DragStartObserver : aura::client::DragDropClientObserver {
    void OnDragStarted() override { drag_started = true; }
    bool drag_started = false;
  } drag_observer;
  base::ScopedObservation<aura::client::DragDropClient,
                          aura::client::DragDropClientObserver>
      drag_observation(&drag_observer);
  drag_observation.Observe(client);

  EXPECT_FALSE(IsDataDragSuppressed());
  {
    auto suppression = DesktopDragDropClientWin::ScopedSuppressForWindowMove();
    EXPECT_TRUE(IsDataDragSuppressed());

    auto data = std::make_unique<ui::OSExchangeData>();
    data->SetString(u"payload");
    EXPECT_EQ(ui::mojom::DragOperation::kNone,
              client->StartDragAndDrop(
                  std::move(data), root_window, widget.GetNativeWindow(),
                  gfx::Point(10, 10), ui::DragDropTypes::DRAG_COPY,
                  ui::mojom::DragEventSource::kMouse));
    EXPECT_FALSE(drag_observer.drag_started);
    EXPECT_FALSE(client->IsDragDropInProgress());
  }
  EXPECT_FALSE(IsDataDragSuppressed());
}

// Overlapping suppression scopes (e.g. a click-hold and a move loop) may be
// released in any order. Drags must stay suppressed until all scopes are gone,
// and must not remain suppressed afterwards.
TEST_F(DesktopWindowTreeHostWinTest, OverlappingWindowMoveSuppression) {
  EXPECT_FALSE(IsDataDragSuppressed());

  auto first = DesktopDragDropClientWin::ScopedSuppressForWindowMove();
  auto second = DesktopDragDropClientWin::ScopedSuppressForWindowMove();
  EXPECT_TRUE(IsDataDragSuppressed());

  // Release the outer scope first.
  first.RunAndReset();
  EXPECT_TRUE(IsDataDragSuppressed());

  second.RunAndReset();
  EXPECT_FALSE(IsDataDragSuppressed());
}

// Verifies that data drags are rejected while `RunMoveLoop()` is active and
// that suppression clears once `RunMoveLoop()` returns.
TEST_F(DesktopWindowTreeHostWinTest, SuppressesDataDragDuringRunMoveLoop) {
  Widget widget;
  widget.Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                           Widget::InitParams::TYPE_WINDOW));
  widget.Show();

  aura::Window* root_window = widget.GetNativeWindow()->GetRootWindow();
  auto* host = static_cast<DesktopWindowTreeHostWin*>(root_window->GetHost());
  HWND hwnd = root_window->GetHost()->GetAcceleratedWidget();
  aura::client::DragDropClient* client =
      aura::client::GetDragDropClient(root_window);
  ASSERT_TRUE(client);

  struct DragStartObserver : aura::client::DragDropClientObserver {
    void OnDragStarted() override { drag_started = true; }
    bool drag_started = false;
  } drag_observer;
  base::ScopedObservation<aura::client::DragDropClient,
                          aura::client::DragDropClientObserver>
      drag_observation(&drag_observer);
  drag_observation.Observe(client);

  bool saw_move_command = false;
  ScopedSysCommandMoveHook hook(
      hwnd, base::BindLambdaForTesting([&]() {
        saw_move_command = true;
        EXPECT_FALSE(host->IsInNativeMoveResizeLoop());
        ASSERT_TRUE(IsDataDragSuppressed());

        auto data = std::make_unique<ui::OSExchangeData>();
        data->SetString(u"payload");
        EXPECT_EQ(ui::mojom::DragOperation::kNone,
                  client->StartDragAndDrop(
                      std::move(data), root_window, widget.GetNativeWindow(),
                      gfx::Point(10, 10), ui::DragDropTypes::DRAG_COPY,
                      ui::mojom::DragEventSource::kMouse));
        EXPECT_FALSE(drag_observer.drag_started);
        EXPECT_FALSE(client->IsDragDropInProgress());
      }));

  EXPECT_FALSE(IsDataDragSuppressed());
  widget.RunMoveLoop(gfx::Vector2d(), Widget::MoveLoopSource::kMouse,
                     Widget::MoveLoopEscapeBehavior::kDontHide);
  EXPECT_TRUE(saw_move_command);
  EXPECT_FALSE(IsDataDragSuppressed());
}

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Screen point and MOUSEEVENTF_* flags (without MOUSEEVENTF_VIRTUALDESK).
using InjectedMouseEvent = std::pair<gfx::Point, int>;

class CancelingDragDropClient : public aura::client::DragDropClient {
 public:
  explicit CancelingDragDropClient(base::RepeatingClosure on_cancel)
      : on_cancel_(std::move(on_cancel)) {}

  // aura::client::DragDropClient:
  ui::mojom::DragOperation StartDragAndDrop(
      std::unique_ptr<ui::OSExchangeData> data,
      aura::Window* root_window,
      aura::Window* source_window,
      const gfx::Point& screen_location,
      int allowed_operations,
      ui::mojom::DragEventSource source) override {
    return ui::mojom::DragOperation::kNone;
  }
  void DragCancel() override { on_cancel_.Run(); }
  bool IsDragDropInProgress() override { return false; }
  void AddObserver(aura::client::DragDropClientObserver* observer) override {}
  void RemoveObserver(aura::client::DragDropClientObserver* observer) override {
  }

 private:
  base::RepeatingClosure on_cancel_;
};

}  // namespace

class DesktopWindowTreeHostWinTouchDragTest
    : public DesktopWindowTreeHostWinTest {
 public:
  DesktopWindowTreeHostWinTouchDragTest() {
    // Keep touch presses dispatched to Aura from moving the system cursor.
    feature_list_.InitAndDisableFeature(features::kEnableTouchDragCursorSync);
  }

  void SetUp() override {
    DesktopWindowTreeHostWinTest::SetUp();
    widget_ = std::make_unique<Widget>();
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    params.bounds = gfx::Rect(100, 100, 200, 200);
    widget_->Init(std::move(params));
    widget_->Show();
    host_ = static_cast<DesktopWindowTreeHostWin*>(
        widget_->GetNativeWindow()->GetHost());
    drag_drop_client_ = std::make_unique<CancelingDragDropClient>(
        base::BindLambdaForTesting([this] {
          // DragCancel() must precede the synthesized MOUSEEVENTF_LEFTUP so
          // DragSourceWin::QueryContinueDrag() returns DRAGDROP_S_CANCEL.
          EXPECT_THAT(mouse_events_, IsEmpty());
          ++drag_cancel_count_;
        }));
    original_drag_drop_client_ =
        aura::client::GetDragDropClient(host_->window());
    aura::client::SetDragDropClient(host_->window(), drag_drop_client_.get());
    DesktopWindowTreeHostWinTestApi(host_).SetSendMouseEventCallbackForTesting(
        base::BindLambdaForTesting(
            [this](const gfx::Point& screen_point, int flags) {
              mouse_events_.emplace_back(screen_point,
                                         flags & ~MOUSEEVENTF_VIRTUALDESK);
            }));
  }

  void TearDown() override {
    if (host_) {
      DesktopWindowTreeHostWinTestApi(host_)
          .SetSendMouseEventCallbackForTesting({});
    }
    if (host_ && widget_->GetNativeView()) {
      aura::client::SetDragDropClient(host_->window(),
                                      original_drag_drop_client_);
    }
    original_drag_drop_client_ = nullptr;
    drag_drop_client_.reset();
    host_ = nullptr;
    widget_.reset();
    DesktopWindowTreeHostWinTest::TearDown();
  }

 protected:
  Widget* widget() { return widget_.get(); }
  DesktopWindowTreeHostWin* host() { return host_; }
  int drag_cancel_count() const { return drag_cancel_count_; }

  bool SendTouch(ui::EventType type,
                 const gfx::Point& client_location,
                 ui::PointerId id) {
    ui::TouchEvent event(type, client_location, base::TimeTicks::Now(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, id));
    static_cast<HWNDMessageHandlerDelegate*>(host_)->HandleTouchEvent(&event);
    return event.handled();
  }

  // Sends a touch pointer message through HWNDMessageHandler. Returns whether
  // it was marked handled.
  bool SendPointerMessage(UINT message,
                          UINT32 os_pointer_id,
                          POINTER_FLAGS flags,
                          const gfx::Point& client_location) {
    const gfx::Point screen_location = ToScreen(client_location);
    POINTER_TOUCH_INFO info = {};
    info.pointerInfo.pointerType = PT_TOUCH;
    info.pointerInfo.pointerId = os_pointer_id;
    info.pointerInfo.pointerFlags = flags;
    info.pointerInfo.ptPixelLocation = screen_location.ToPOINT();
    info.pointerInfo.ptPixelLocationRaw = screen_location.ToPOINT();
    return DesktopWindowTreeHostWinTestApi(host_).SimulateTouchEventForTesting(
        message, os_pointer_id,
        MAKELPARAM(screen_location.x(), screen_location.y()), info);
  }

  // Closes the widget synchronously, first clearing the pointers that would
  // otherwise dangle.
  void CloseNowAndForgetHost() {
    host_ = nullptr;
    original_drag_drop_client_ = nullptr;
    widget_->CloseNow();
  }

  gfx::Point ToScreen(const gfx::Point& client_location) {
    POINT point = client_location.ToPOINT();
    ::ClientToScreen(DesktopWindowTreeHostWinTestApi(host_).GetHWND(), &point);
    return gfx::Point(point);
  }

  std::vector<InjectedMouseEvent> TakeMouseEvents() {
    return std::exchange(mouse_events_, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<Widget> widget_;
  raw_ptr<DesktopWindowTreeHostWin> host_ = nullptr;
  raw_ptr<aura::client::DragDropClient> original_drag_drop_client_ = nullptr;
  std::unique_ptr<CancelingDragDropClient> drag_drop_client_;
  int drag_cancel_count_ = 0;
  std::vector<InjectedMouseEvent> mouse_events_;
};

// Verifies that the initiating touch drives cursor movement and drop location.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, FollowsItsTouch) {
  constexpr ui::PointerId kDragTouch = 0;
  constexpr gfx::Point kStart(150, 150);
  host()->StartTouchDrag(kStart, kDragTouch);
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{kStart, MOUSEEVENTF_LEFTDOWN},
                          InjectedMouseEvent{kStart, MOUSEEVENTF_MOVE}));

  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchMoved, gfx::Point(20, 20), kDragTouch));
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{ToScreen(gfx::Point(20, 20)),
                                             MOUSEEVENTF_MOVE}));

  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchReleased, gfx::Point(30, 40), kDragTouch));
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{ToScreen(gfx::Point(30, 40)),
                                             MOUSEEVENTF_LEFTUP}));

  // Subsequent FinishTouchDrag() calls (e.g. after ::DoDragDrop exits) no-op.
  host()->FinishTouchDrag(kStart);
  EXPECT_THAT(TakeMouseEvents(), IsEmpty());
}

// Verifies that calling FinishTouchDrag() while a drag is still active (e.g.
// when ::DoDragDrop exits early on Esc) releases the synthesized mouse button
// and resets drag tracking so subsequent touches dispatch to Aura normally.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, FinishTouchDragEndsActiveDrag) {
  ui::test::TestEventHandler touch_counter;
  host()->window()->AddPreTargetHandler(&touch_counter);

  constexpr ui::PointerId kDragTouch = 0;
  constexpr gfx::Point kStart(150, 150);
  host()->StartTouchDrag(kStart, kDragTouch);
  TakeMouseEvents();

  // Touch events during the drag bypass Aura dispatch.
  SendTouch(ui::EventType::kTouchMoved, gfx::Point(20, 20), kDragTouch);
  EXPECT_EQ(0, touch_counter.num_touch_events());
  TakeMouseEvents();

  host()->FinishTouchDrag(kStart);
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{kStart, MOUSEEVENTF_LEFTUP}));

  // Subsequent touches for kDragTouch now dispatch through Aura normally
  // without synthesizing mouse events.
  SendTouch(ui::EventType::kTouchPressed, gfx::Point(20, 20), kDragTouch);
  SendTouch(ui::EventType::kTouchMoved, gfx::Point(30, 30), kDragTouch);
  SendTouch(ui::EventType::kTouchReleased, gfx::Point(30, 30), kDragTouch);
  EXPECT_EQ(3, touch_counter.num_touch_events());
  EXPECT_THAT(TakeMouseEvents(), IsEmpty());

  host()->window()->RemovePreTargetHandler(&touch_counter);
}

// Verifies that touches other than the initiating touch are ignored during a
// touch drag and cannot steer or drop it.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, IgnoresOtherTouches) {
  // Use a non-zero id for the drag touch so hardcoding id 0 would fail.
  constexpr ui::PointerId kDragTouch = 1;
  constexpr ui::PointerId kOtherTouch = 0;
  host()->StartTouchDrag(gfx::Point(150, 150), kDragTouch);
  TakeMouseEvents();

  for (ui::EventType type :
       {ui::EventType::kTouchPressed, ui::EventType::kTouchMoved,
        ui::EventType::kTouchReleased, ui::EventType::kTouchCancelled}) {
    SCOPED_TRACE(ui::EventTypeName(type));
    EXPECT_TRUE(SendTouch(type, gfx::Point(5, 5), kOtherTouch));
    EXPECT_THAT(TakeMouseEvents(), IsEmpty());
    EXPECT_EQ(0, drag_cancel_count());
  }

  // The drag still drops at the initiating touch's release location.
  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchReleased, gfx::Point(20, 20), kDragTouch));
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{ToScreen(gfx::Point(20, 20)),
                                             MOUSEEVENTF_LEFTUP}));
}

// Verifies that EnvInputStateController clears the touch state when a touch
// drag consumes the release or cancel event, so Env::is_touch_down() and
// touch_ids_down() reset and later single-touch drags are not refused.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, ReleaseUpdatesTouchState) {
  aura::Env* env = aura::Env::GetInstance();
  const aura::EnvInputStateController* controller = env->env_controller();

  for (ui::EventType end_type :
       {ui::EventType::kTouchReleased, ui::EventType::kTouchCancelled}) {
    SCOPED_TRACE(ui::EventTypeName(end_type));
    constexpr ui::PointerId kDragTouch = 0;
    SendTouch(ui::EventType::kTouchPressed, gfx::Point(20, 20), kDragTouch);
    ASSERT_EQ(1u << kDragTouch, controller->touch_ids_down());

    host()->StartTouchDrag(gfx::Point(150, 150), kDragTouch);
    TakeMouseEvents();
    EXPECT_TRUE(SendTouch(end_type, gfx::Point(20, 20), kDragTouch));
    EXPECT_EQ(end_type == ui::EventType::kTouchCancelled ? 1 : 0,
              drag_cancel_count());
    EXPECT_THAT(TakeMouseEvents(),
                ElementsAre(InjectedMouseEvent{ToScreen(gfx::Point(20, 20)),
                                               MOUSEEVENTF_LEFTUP}));
    EXPECT_FALSE(env->is_touch_down());
    EXPECT_EQ(0u, controller->touch_ids_down());
  }

  // A subsequent touch is now recognized as the sole active touch.
  constexpr ui::PointerId kNextTouch = 1;
  constexpr ui::PointerId kOtherTouch = 2;
  SendTouch(ui::EventType::kTouchPressed, gfx::Point(20, 20), kNextTouch);
  EXPECT_EQ(1u << kNextTouch, controller->touch_ids_down());
  SendTouch(ui::EventType::kTouchPressed, gfx::Point(5, 5), kOtherTouch);
  host()->StartTouchDrag(gfx::Point(150, 150), kNextTouch);
  TakeMouseEvents();
  widget()->Close();

  // While the widget is closing, cancelling the drag touch still cancels the
  // drag and clears its state.
  EXPECT_TRUE(SendTouch(ui::EventType::kTouchCancelled, gfx::Point(20, 20),
                        kNextTouch));
  EXPECT_EQ(2, drag_cancel_count());
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{ToScreen(gfx::Point(20, 20)),
                                             MOUSEEVENTF_LEFTUP}));
  EXPECT_EQ(1u << kOtherTouch, controller->touch_ids_down());

  // Releasing another touch clears its state too.
  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchReleased, gfx::Point(5, 5), kOtherTouch));
  EXPECT_FALSE(env->is_touch_down());
  EXPECT_EQ(0u, controller->touch_ids_down());

  // New presses are handled but not tracked.
  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchPressed, gfx::Point(5, 5), kOtherTouch));
  EXPECT_EQ(0u, controller->touch_ids_down());
}

// Verifies that destroying the host during a touch drag cancels the drag and
// clears the drag touch's state, since the drag client that would otherwise
// finish the drag is destroyed first.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, HostDestructionCancelsDrag) {
  aura::Env* env = aura::Env::GetInstance();
  const aura::EnvInputStateController* controller = env->env_controller();

  constexpr ui::PointerId kDragTouch = 0;
  SendTouch(ui::EventType::kTouchPressed, gfx::Point(20, 20), kDragTouch);
  ASSERT_EQ(1u << kDragTouch, controller->touch_ids_down());
  host()->StartTouchDrag(gfx::Point(150, 150), kDragTouch);
  TakeMouseEvents();
  const gfx::Point client_origin_in_screen = ToScreen(gfx::Point());

  CloseNowAndForgetHost();
  EXPECT_EQ(1, drag_cancel_count());
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{client_origin_in_screen,
                                             MOUSEEVENTF_LEFTUP}));
  EXPECT_FALSE(env->is_touch_down());
  EXPECT_EQ(0u, controller->touch_ids_down());
}

namespace {

constexpr POINTER_FLAGS kPointerDownFlags =
    POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;

}  // namespace

// Verifies that losing capture of a pointer cancels its touch and releases its
// id, since no WM_POINTERUP follows.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, PointerCaptureLossCancelsTouch) {
  const aura::EnvInputStateController* controller =
      aura::Env::GetInstance()->env_controller();

  SendPointerMessage(WM_POINTERDOWN, 42, kPointerDownFlags, gfx::Point(20, 20));
  ASSERT_EQ(1u, controller->touch_ids_down());

  // Left unhandled so DefWindowProc still receives the notification.
  EXPECT_FALSE(SendPointerMessage(WM_POINTERCAPTURECHANGED, 42,
                                  POINTER_FLAG_INRANGE |
                                      POINTER_FLAG_INCONTACT |
                                      POINTER_FLAG_CAPTURECHANGED,
                                  gfx::Point(20, 20)));
  EXPECT_EQ(0u, controller->touch_ids_down());

  // The id was released, so the next pointer is mapped to it again.
  SendPointerMessage(WM_POINTERDOWN, 43, kPointerDownFlags, gfx::Point(20, 20));
  EXPECT_EQ(1u, controller->touch_ids_down());
  SendPointerMessage(WM_POINTERUP, 43, POINTER_FLAG_UP, gfx::Point(20, 20));
  EXPECT_EQ(0u, controller->touch_ids_down());
}

// Verifies that losing capture of the drag touch cancels the drag rather than
// committing a drop.
TEST_F(DesktopWindowTreeHostWinTouchDragTest,
       PointerCaptureLossCancelsTouchDrag) {
  const aura::EnvInputStateController* controller =
      aura::Env::GetInstance()->env_controller();

  SendPointerMessage(WM_POINTERDOWN, 42, kPointerDownFlags, gfx::Point(20, 20));
  ASSERT_EQ(1u, controller->touch_ids_down());
  host()->StartTouchDrag(gfx::Point(150, 150), /*pointer_id=*/0);
  TakeMouseEvents();

  EXPECT_FALSE(SendPointerMessage(WM_POINTERCAPTURECHANGED, 42,
                                  POINTER_FLAG_INRANGE |
                                      POINTER_FLAG_INCONTACT |
                                      POINTER_FLAG_CAPTURECHANGED,
                                  gfx::Point(30, 40)));
  EXPECT_EQ(1, drag_cancel_count());
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{ToScreen(gfx::Point(30, 40)),
                                             MOUSEEVENTF_LEFTUP}));
  EXPECT_EQ(0u, controller->touch_ids_down());
}

// Verifies that a client-area canceled WM_POINTERUP or WM_POINTERUPDATE on
// either a system-drawn or custom-drawn frame cancels the touch and is marked
// handled, like a release.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, CanceledPointerUpIsHandled) {
  const aura::EnvInputStateController* controller =
      aura::Env::GetInstance()->env_controller();
  // Away from the caption, whose messages are left to DefWindowProc.
  constexpr gfx::Point kLocation(100, 100);

  // Only GetFrameMode() needs to change. FrameTypeChanged() is not called
  // since it requires a system-drawn frame.
  for (const auto& [frame_type, expected_mode] :
       {std::pair{Widget::FrameType::kForceNative, FrameMode::SYSTEM_DRAWN},
        std::pair{Widget::FrameType::kForceCustom, FrameMode::CUSTOM_DRAWN}}) {
    SCOPED_TRACE(static_cast<int>(expected_mode));
    widget()->set_frame_type(frame_type);
    ASSERT_EQ(expected_mode,
              static_cast<HWNDMessageHandlerDelegate*>(host())->GetFrameMode());

    SendPointerMessage(WM_POINTERDOWN, 42, kPointerDownFlags, kLocation);
    ASSERT_EQ(1u, controller->touch_ids_down());

    EXPECT_TRUE(SendPointerMessage(
        WM_POINTERUP, 42, POINTER_FLAG_UP | POINTER_FLAG_CANCELED, kLocation));
    EXPECT_EQ(0u, controller->touch_ids_down());

    SendPointerMessage(WM_POINTERDOWN, 43, kPointerDownFlags, kLocation);
    ASSERT_EQ(1u, controller->touch_ids_down());

    EXPECT_TRUE(SendPointerMessage(WM_POINTERUPDATE, 43,
                                   POINTER_FLAG_UPDATE | POINTER_FLAG_CANCELED,
                                   kLocation));
    EXPECT_EQ(0u, controller->touch_ids_down());
  }
}

// Verifies that non-press messages for pointers this window is not tracking
// are ignored and left to DefWindowProc.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, IgnoresUntrackedPointers) {
  const aura::EnvInputStateController* controller =
      aura::Env::GetInstance()->env_controller();

  EXPECT_FALSE(SendPointerMessage(WM_POINTERUP, 42, POINTER_FLAG_UP,
                                  gfx::Point(20, 20)));
  EXPECT_FALSE(SendPointerMessage(WM_POINTERUPDATE, 42,
                                  POINTER_FLAG_UPDATE | POINTER_FLAG_CANCELED,
                                  gfx::Point(20, 20)));
  EXPECT_FALSE(SendPointerMessage(
      WM_POINTERCAPTURECHANGED, 42,
      POINTER_FLAG_INRANGE | POINTER_FLAG_CAPTURECHANGED, gfx::Point(20, 20)));
  EXPECT_EQ(0u, controller->touch_ids_down());

  // No id was generated for the untracked pointer, so the next pointer is
  // mapped to the first id.
  SendPointerMessage(WM_POINTERDOWN, 43, kPointerDownFlags, gfx::Point(20, 20));
  EXPECT_EQ(1u, controller->touch_ids_down());
  SendPointerMessage(WM_POINTERUP, 43, POINTER_FLAG_UP, gfx::Point(20, 20));
}

// Verifies that a secondary touch pressed during a touch drag, which cannot
// steer the drag, is still tracked by EnvInputStateController: releasing it
// mid-drag clears its state, and holding it past the end of the drag keeps it
// reported as down.
TEST_F(DesktopWindowTreeHostWinTouchDragTest, TracksOtherTouchesDuringDrag) {
  aura::Env* env = aura::Env::GetInstance();
  const aura::EnvInputStateController* controller = env->env_controller();

  constexpr ui::PointerId kDragTouch = 0;
  constexpr ui::PointerId kOtherTouch = 1;
  SendTouch(ui::EventType::kTouchPressed, gfx::Point(20, 20), kDragTouch);
  host()->StartTouchDrag(gfx::Point(150, 150), kDragTouch);
  TakeMouseEvents();

  // Pressing and releasing another touch mid-drag updates touch_ids_down()
  // without steering or ending the drag.
  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchPressed, gfx::Point(5, 5), kOtherTouch));
  EXPECT_THAT(TakeMouseEvents(), IsEmpty());
  EXPECT_EQ((1u << kDragTouch) | (1u << kOtherTouch),
            controller->touch_ids_down());

  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchReleased, gfx::Point(5, 5), kOtherTouch));
  EXPECT_THAT(TakeMouseEvents(), IsEmpty());
  EXPECT_EQ(1u << kDragTouch, controller->touch_ids_down());

  // Pressing another touch mid-drag and holding it past the drag's end leaves
  // it marked as down until it is released.
  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchPressed, gfx::Point(5, 5), kOtherTouch));
  EXPECT_EQ((1u << kDragTouch) | (1u << kOtherTouch),
            controller->touch_ids_down());

  EXPECT_TRUE(
      SendTouch(ui::EventType::kTouchReleased, gfx::Point(20, 20), kDragTouch));
  EXPECT_THAT(TakeMouseEvents(),
              ElementsAre(InjectedMouseEvent{ToScreen(gfx::Point(20, 20)),
                                             MOUSEEVENTF_LEFTUP}));
  EXPECT_TRUE(env->is_touch_down());
  EXPECT_EQ(1u << kOtherTouch, controller->touch_ids_down());

  SendTouch(ui::EventType::kTouchReleased, gfx::Point(5, 5), kOtherTouch);
  EXPECT_FALSE(env->is_touch_down());
  EXPECT_EQ(0u, controller->touch_ids_down());
}

namespace {

DWORD GetExpectedExclusionAffinity() {
  return (base::win::GetVersion() >= base::win::Version::WIN10_20H1)
             ? static_cast<DWORD>(WDA_EXCLUDEFROMCAPTURE)
             : static_cast<DWORD>(WDA_MONITOR);
}

// Helper to initialize and show a widget with simulated local session for
// consistent capture exclusion testing.
HWND InitTestWidget(Widget& widget,
                    Widget::InitParams params,
                    bool exclude_capture = false) {
  widget.Init(std::move(params));
  auto* host = static_cast<DesktopWindowTreeHostWin*>(
      widget.GetNativeWindow()->GetHost());
  DesktopWindowTreeHostWinTestApi host_api(host);
  host_api.SetRemoteSessionForTesting(false);
  if (exclude_capture) {
    widget.SetExcludeFromScreenCapture(true);
  }
  widget.Show();
  return host_api.GetHWND();
}

// Helper to find all active Win32 #32768 popup menu windows on the thread.
std::vector<HWND> FindActivePopupMenuHWNDs() {
  std::vector<HWND> hwnds;
  ::EnumThreadWindows(
      ::GetCurrentThreadId(),
      [](HWND hwnd, LPARAM lParam) -> BOOL {
        constexpr wchar_t kSystemMenuClassName[] = L"#32768";
        wchar_t class_name[32];
        const int len = ::GetClassName(hwnd, class_name, std::size(class_name));
        if (len > 0 &&
            std::wstring_view(class_name, static_cast<size_t>(len)) ==
                kSystemMenuClassName) {
          reinterpret_cast<std::vector<HWND>*>(lParam)->push_back(hwnd);
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&hwnds));
  return hwnds;
}

// Helper to find the active Win32 #32768 popup menu window on the thread.
HWND FindActivePopupMenuHWND() {
  const std::vector<HWND> hwnds = FindActivePopupMenuHWNDs();
  return hwnds.empty() ? nullptr : hwnds.front();
}

// Helper to verify that a child window inherits capture exclusion from its
// parent and dynamically tracks updates when parent exclusion is toggled.
void VerifyExclusionPropagation(Widget* parent_widget, HWND child_hwnd) {
  SCOPED_TRACE("VerifyExclusionPropagation");
  DWORD affinity = WDA_NONE;
  EXPECT_TRUE(::GetWindowDisplayAffinity(child_hwnd, &affinity));
  EXPECT_EQ(GetExpectedExclusionAffinity(), affinity);

  // Verify dynamic downward propagation: when parent's capture exclusion is
  // disabled, the child should also be updated immediately.
  parent_widget->SetExcludeFromScreenCapture(false);
  EXPECT_TRUE(::GetWindowDisplayAffinity(child_hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);

  // Toggling parent's capture exclusion back on should also propagate down.
  parent_widget->SetExcludeFromScreenCapture(true);
  EXPECT_TRUE(::GetWindowDisplayAffinity(child_hwnd, &affinity));
  EXPECT_EQ(GetExpectedExclusionAffinity(), affinity);
}

// Helper to display a native popup menu modally, locate its Win32 #32768
// window, execute a test callback, and dismiss the menu.
void ShowTestPopupMenu(HWND hwnd, base::FunctionRef<void(HWND)> callback) {
  struct Context {
    base::FunctionRef<void(HWND)> callback;
    bool callback_executed = false;
  } context{callback};

  // Use a thread-local pointer to bridge the C++ lambda into the Win32
  // TIMERPROC callback for the duration of the synchronous modal loop.
  static thread_local Context* g_context = nullptr;
  g_context = &context;

  // When tests run in parallel, another test process may steal foreground
  // focus and cause TrackPopupMenu to dismiss prematurely. Retry if needed.
  for (int attempt = 0; attempt < 5 && !context.callback_executed; ++attempt) {
    ::BringWindowToTop(hwnd);
    ::SetActiveWindow(hwnd);
    ::SetForegroundWindow(hwnd);

    // Use a thread timer (null HWND) to ensure timer messages are delivered
    // directly during the modal TrackPopupMenu message loop.
    UINT_PTR timer_id =
        ::SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR id, DWORD) {
          if (!g_context || g_context->callback_executed) {
            return;
          }

          if (HWND menu_hwnd = FindActivePopupMenuHWND()) {
            // Manually pump Chromium's task queue to allow production PostTask
            // to execute while inside this Win32 timer tick.
            base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, run_loop.QuitClosure());
            run_loop.Run();

            g_context->callback_executed = true;
            ::KillTimer(nullptr, id);
            // Execute the callback outside of EnumThreadWindows to
            // avoid nested EnumThreadWindows calls on the same
            // thread when modifying widget capture exclusion inside
            // the callback.
            g_context->callback(menu_hwnd);
            ::EndMenu();
          }
        });

    HMENU menu = ::CreatePopupMenu();
    ::AppendMenu(menu, MF_STRING, 1, L"Test Item");
    ::TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NOANIMATION, 0, 0,
                     0, hwnd, nullptr);
    ::DestroyMenu(menu);
    ::KillTimer(nullptr, timer_id);
  }

  EXPECT_TRUE(context.callback_executed);
  g_context = nullptr;
}

// Helper to display a native popup menu with a submenu modally, locate both
// Win32 #32768 windows, execute a test callback, and dismiss the menu.
void ShowTestPopupMenuWithSubMenu(
    HWND hwnd,
    base::FunctionRef<void(const std::vector<HWND>&)> callback) {
  struct Context {
    base::FunctionRef<void(const std::vector<HWND>&)> callback;
    bool callback_executed = false;
    int tick_count = 0;
  } context{callback};

  static thread_local Context* g_context = nullptr;
  g_context = &context;

  // When tests run in parallel, another test process may steal foreground
  // focus and cause TrackPopupMenu to dismiss prematurely. Retry if needed.
  for (int attempt = 0; attempt < 5 && !context.callback_executed; ++attempt) {
    g_context->tick_count = 0;

    ::BringWindowToTop(hwnd);
    ::SetActiveWindow(hwnd);
    ::SetForegroundWindow(hwnd);

    UINT_PTR timer_id =
        ::SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR id, DWORD) {
          if (!g_context || g_context->callback_executed) {
            return;
          }

          std::vector<HWND> hwnds = FindActivePopupMenuHWNDs();
          if (hwnds.size() >= 2) {
            // Manually pump Chromium's task queue to allow production PostTask
            // to execute while inside this Win32 timer tick.
            base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, run_loop.QuitClosure());
            run_loop.Run();

            g_context->callback_executed = true;
            ::KillTimer(nullptr, id);
            g_context->callback(hwnds);
            ::EndMenu();
          } else if (hwnds.size() == 1) {
            // Send keystrokes on separate timer ticks to navigate into the
            // submenu. VK_DOWN selects the item; VK_RIGHT expands the submenu.
            const int step = g_context->tick_count++ % 4;
            if (step == 0) {
              ::PostMessage(hwnds[0], WM_KEYDOWN, VK_DOWN, 0);
              ::PostMessage(hwnds[0], WM_KEYUP, VK_DOWN, 0);
            } else if (step == 1) {
              ::PostMessage(hwnds[0], WM_KEYDOWN, VK_RIGHT, 0);
              ::PostMessage(hwnds[0], WM_KEYUP, VK_RIGHT, 0);
            }
          }
        });

    HMENU sub_menu = ::CreatePopupMenu();
    ::AppendMenu(sub_menu, MF_STRING, 2, L"SubItem");
    HMENU menu = ::CreatePopupMenu();
    ::AppendMenu(menu, MF_POPUP | MF_STRING,
                 reinterpret_cast<UINT_PTR>(sub_menu), L"SubMenu");
    ::TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NOANIMATION, 0, 0,
                     0, hwnd, nullptr);
    ::DestroyMenu(menu);
    ::KillTimer(nullptr, timer_id);
  }

  EXPECT_TRUE(context.callback_executed);
  g_context = nullptr;
}

}  // namespace

TEST_F(DesktopWindowTreeHostWinTest, ExcludeActiveSystemMenuFromCapture) {
  Widget widget;
  HWND hwnd =
      InitTestWidget(widget,
                     CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW),
                     /*exclude_capture=*/true);

  ShowTestPopupMenu(hwnd, [&](HWND menu_hwnd) {
    DWORD affinity = WDA_NONE;
    EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
    EXPECT_EQ(GetExpectedExclusionAffinity(), affinity);
  });
  widget.CloseNow();
}

TEST_F(DesktopWindowTreeHostWinTest, ExcludeActiveSystemSubMenuFromCapture) {
  Widget widget;
  HWND hwnd =
      InitTestWidget(widget,
                     CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW),
                     /*exclude_capture=*/true);

  ShowTestPopupMenuWithSubMenu(hwnd, [&](const std::vector<HWND>& hwnds) {
    ASSERT_GE(hwnds.size(), 2u);
    for (HWND menu_hwnd : hwnds) {
      DWORD affinity = WDA_NONE;
      EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
      EXPECT_EQ(GetExpectedExclusionAffinity(), affinity);
    }
  });
  widget.CloseNow();
}

TEST_F(DesktopWindowTreeHostWinTest,
       ExcludeActiveSystemSubMenuFromCaptureUpdate) {
  Widget widget;
  HWND hwnd =
      InitTestWidget(widget,
                     CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW),
                     /*exclude_capture=*/false);

  ShowTestPopupMenuWithSubMenu(hwnd, [&](const std::vector<HWND>& hwnds) {
    ASSERT_GE(hwnds.size(), 2u);
    for (HWND menu_hwnd : hwnds) {
      DWORD affinity = WDA_NONE;
      EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
      EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);
    }

    // Enable capture exclusion while sub menu is open.
    widget.SetExcludeFromScreenCapture(true);
    for (HWND menu_hwnd : hwnds) {
      DWORD affinity = WDA_NONE;
      EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
      EXPECT_EQ(GetExpectedExclusionAffinity(), affinity);
    }

    // Disable capture exclusion while sub menu is open.
    widget.SetExcludeFromScreenCapture(false);
    for (HWND menu_hwnd : hwnds) {
      DWORD affinity = WDA_NONE;
      EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
      EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);
    }
  });
  widget.CloseNow();
}

TEST_F(DesktopWindowTreeHostWinTest, ExcludeActiveSystemMenuFromCaptureUpdate) {
  Widget widget;
  HWND hwnd =
      InitTestWidget(widget,
                     CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW),
                     /*exclude_capture=*/false);

  ShowTestPopupMenu(hwnd, [&](HWND menu_hwnd) {
    DWORD affinity = WDA_NONE;
    EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
    EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);

    // Enable capture exclusion while menu is open.
    widget.SetExcludeFromScreenCapture(true);
    EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
    EXPECT_EQ(GetExpectedExclusionAffinity(), affinity);

    // Disable capture exclusion while menu is open.
    widget.SetExcludeFromScreenCapture(false);
    EXPECT_TRUE(::GetWindowDisplayAffinity(menu_hwnd, &affinity));
    EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);
  });
  widget.CloseNow();
}

TEST_F(DesktopWindowTreeHostWinTest, ExcludeOwnedWindowsFromCapture) {
  Widget parent_widget;
  HWND parent_hwnd =
      InitTestWidget(parent_widget,
                     CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW),
                     /*exclude_capture=*/true);

  // Create an owned/child top-level widget (like a bubble or menu).
  Widget child_widget;
  Widget::InitParams child_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_MENU);
  child_params.parent = parent_widget.GetNativeWindow();
  HWND child_hwnd = InitTestWidget(child_widget, std::move(child_params));

  // Verify that the child window's Win32 owner is indeed the parent window.
  EXPECT_EQ(parent_hwnd, ::GetWindow(child_hwnd, GW_OWNER));

  VerifyExclusionPropagation(&parent_widget, child_hwnd);

  child_widget.CloseNow();
  parent_widget.CloseNow();
}

TEST_F(DesktopWindowTreeHostWinTest, ExcludeContextWindowsFromCapture) {
  Widget parent_widget;
  HWND parent_hwnd =
      InitTestWidget(parent_widget,
                     CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW),
                     /*exclude_capture=*/true);

  // Create a descendant aura::Window inside the parent widget (simulating a
  // view or child window such as the search bar / FindBarHost).
  auto* descendant_window =
      new aura::Window(nullptr, aura::client::WINDOW_TYPE_CONTROL);
  descendant_window->Init(ui::LAYER_NOT_DRAWN);
  parent_widget.GetNativeWindow()->AddChild(descendant_window);

  // Create a tooltip widget using params.context = descendant_window, exactly
  // as corewm::TooltipAura does.
  Widget tooltip_widget;
  Widget::InitParams tooltip_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_TOOLTIP);
  tooltip_params.context = descendant_window;
  HWND tooltip_hwnd = InitTestWidget(tooltip_widget, std::move(tooltip_params));

  // Verify that the tooltip window's Win32 owner is resolved to parent window.
  EXPECT_EQ(parent_hwnd, ::GetWindow(tooltip_hwnd, GW_OWNER));

  VerifyExclusionPropagation(&parent_widget, tooltip_hwnd);

  tooltip_widget.CloseNow();
  parent_widget.CloseNow();
}

// Display affinity must not be propagated to hidden owned windows, since that
// makes DWM draw them as blank rectangles. Chromium widgets pick it up when
// they are shown.
TEST_F(DesktopWindowTreeHostWinTest,
       ExcludeFromCaptureSkipsHiddenOwnedWindows) {
  Widget parent_widget;
  HWND parent_hwnd =
      InitTestWidget(parent_widget,
                     CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                  Widget::InitParams::TYPE_WINDOW),
                     /*exclude_capture=*/false);

  // Simulate a hidden non-Chromium window owned by `parent_hwnd` on the UI
  // thread (e.g. a helper window of a third-party input method).
  HWND hidden_hwnd =
      ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 100, 100,
                        parent_hwnd, nullptr, nullptr, nullptr);
  ASSERT_NE(nullptr, hidden_hwnd);

  // Also create an owned Chromium widget that has not been shown yet.
  Widget child_widget;
  Widget::InitParams child_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_MENU);
  child_params.parent = parent_widget.GetNativeWindow();
  child_widget.Init(std::move(child_params));
  HWND child_hwnd =
      child_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();

  // Enabling exclusion on the parent must not apply affinity to hidden owned
  // windows.
  parent_widget.SetExcludeFromScreenCapture(true);
  DWORD affinity = WDA_NONE;
  EXPECT_TRUE(::GetWindowDisplayAffinity(hidden_hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);
  EXPECT_TRUE(::GetWindowDisplayAffinity(child_hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);

  // Once shown, the Chromium child widget inherits its owner's affinity, while
  // the hidden non-Chromium window remains untouched.
  child_widget.Show();
  EXPECT_TRUE(::GetWindowDisplayAffinity(child_hwnd, &affinity));
  EXPECT_EQ(GetExpectedExclusionAffinity(), affinity);
  EXPECT_TRUE(::GetWindowDisplayAffinity(hidden_hwnd, &affinity));
  EXPECT_EQ(static_cast<DWORD>(WDA_NONE), affinity);

  ::DestroyWindow(hidden_hwnd);
  child_widget.CloseNow();
  parent_widget.CloseNow();
}

TEST_F(DesktopWindowTreeHostWinTest, ContextTooltipAccessibilityTree) {
  // HWND ownership: browser -> bubble -> tooltip. The context-created tooltip
  // has no Widget parent and must not also appear directly under browser.
  using Microsoft::WRL::ComPtr;
  const auto root_delegate = [](Widget& widget) {
    return ui::AXPlatformNode::FromNativeViewAccessible(
               widget.GetRootView()->GetNativeViewAccessible())
        ->GetDelegate();
  };
  const auto fragment = [](gfx::NativeViewAccessible accessible) {
    ComPtr<IRawElementProviderFragment> result;
    EXPECT_HRESULT_SUCCEEDED(accessible->QueryInterface(IID_PPV_ARGS(&result)));
    return result;
  };
  const auto navigate = [](IRawElementProviderFragment* from,
                           NavigateDirection direction) {
    ComPtr<IRawElementProviderFragment> result;
    EXPECT_HRESULT_SUCCEEDED(from->Navigate(direction, &result));
    return result;
  };

  Widget browser;
  HWND browser_hwnd = InitTestWidget(
      browser, CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                            Widget::InitParams::TYPE_WINDOW));
  auto* browser_root = root_delegate(browser);
  const size_t browser_children = browser_root->GetChildCount();

  Widget bubble;
  auto bubble_params = CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                    Widget::InitParams::TYPE_BUBBLE);
  bubble_params.native_widget = new DesktopNativeWidgetAura(&bubble);
  bubble_params.bounds = gfx::Rect(100, 100, 200, 100);
  bubble_params.parent = browser.GetNativeWindow();
  HWND bubble_hwnd = InitTestWidget(bubble, std::move(bubble_params));
  ASSERT_EQ(browser_hwnd, ::GetWindow(bubble_hwnd, GW_OWNER));
  auto* bubble_root = root_delegate(bubble);
  const size_t bubble_children = bubble_root->GetChildCount();

  auto* descendant =
      new aura::Window(nullptr, aura::client::WINDOW_TYPE_CONTROL);
  descendant->Init(ui::LAYER_NOT_DRAWN);
  bubble.GetNativeWindow()->AddChild(descendant);

  Widget tooltip;
  auto tooltip_params = CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                     Widget::InitParams::TYPE_TOOLTIP);
  tooltip_params.context = descendant;
  HWND tooltip_hwnd = InitTestWidget(tooltip, std::move(tooltip_params));
  ASSERT_EQ(bubble_hwnd, ::GetWindow(tooltip_hwnd, GW_OWNER));
  ASSERT_EQ(nullptr, tooltip.parent());
  ASSERT_TRUE(
      Widget::GetAllOwnedWidgets(browser.GetNativeView()).contains(&tooltip));

  EXPECT_EQ(browser_children + 1, browser_root->GetChildCount());
  EXPECT_EQ(bubble.GetRootView()->GetNativeViewAccessible(),
            browser_root->ChildAtIndex(browser_children));
  ASSERT_EQ(bubble_children + 1, bubble_root->GetChildCount());
  EXPECT_EQ(tooltip.GetRootView()->GetNativeViewAccessible(),
            bubble_root->ChildAtIndex(bubble_children));

  auto browser_provider =
      fragment(browser.GetRootView()->GetNativeViewAccessible());
  auto bubble_provider =
      fragment(bubble.GetRootView()->GetNativeViewAccessible());
  auto* bubble_fragment_root =
      ui::AXFragmentRootWin::GetForAcceleratedWidget(bubble_hwnd);
  auto* tooltip_fragment_root =
      ui::AXFragmentRootWin::GetForAcceleratedWidget(tooltip_hwnd);
  ASSERT_NE(nullptr, bubble_fragment_root);
  ASSERT_NE(nullptr, tooltip_fragment_root);
  auto bubble_fragment =
      fragment(bubble_fragment_root->GetNativeViewAccessible());
  auto tooltip_fragment =
      fragment(tooltip_fragment_root->GetNativeViewAccessible());
  // Expected UIA path (ordinary view children omitted):
  //   browser root view
  //     bubble fragment root
  //       bubble root view
  //         tooltip fragment root
  //           tooltip root view
  EXPECT_EQ(
      bubble_fragment.Get(),
      navigate(browser_provider.Get(), NavigateDirection_LastChild).Get());
  EXPECT_EQ(tooltip_fragment.Get(),
            navigate(bubble_provider.Get(), NavigateDirection_LastChild).Get());
  EXPECT_EQ(browser_provider.Get(),
            navigate(bubble_fragment.Get(), NavigateDirection_Parent).Get());
  EXPECT_EQ(bubble_provider.Get(),
            navigate(tooltip_fragment.Get(), NavigateDirection_Parent).Get());
  EXPECT_EQ(
      nullptr,
      navigate(bubble_fragment.Get(), NavigateDirection_NextSibling).Get());
  EXPECT_EQ(
      nullptr,
      navigate(tooltip_fragment.Get(), NavigateDirection_NextSibling).Get());
  auto previous =
      navigate(tooltip_fragment.Get(), NavigateDirection_PreviousSibling);
  ASSERT_NE(nullptr, previous.Get());
  EXPECT_NE(tooltip_fragment.Get(), previous.Get());
  EXPECT_EQ(tooltip_fragment.Get(),
            navigate(previous.Get(), NavigateDirection_NextSibling).Get());

  ASSERT_NE(browser.GetFocusManager(), bubble.GetFocusManager());
  bubble.GetContentsView()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  bubble.GetFocusManager()->SetFocusedView(bubble.GetContentsView());
  EXPECT_EQ(browser_children + 1, browser_root->GetChildCount());
  EXPECT_EQ(bubble_children + 1, bubble_root->GetChildCount());
  EXPECT_EQ(browser_provider.Get(),
            navigate(bubble_fragment.Get(), NavigateDirection_Parent).Get());
  EXPECT_EQ(bubble_provider.Get(),
            navigate(tooltip_fragment.Get(), NavigateDirection_Parent).Get());
  bubble.GetFocusManager()->SetFocusedView(nullptr);

  Widget sibling;
  auto sibling_params = CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                     Widget::InitParams::TYPE_TOOLTIP);
  sibling_params.context = descendant;
  InitTestWidget(sibling, std::move(sibling_params));
  EXPECT_EQ(bubble_children + 2, bubble_root->GetChildCount());

  // bubble -> sibling remains exposed; the cached hidden tooltip fragment
  // must not claim a parent or navigate through that parent's child list.
  tooltip.Hide();
  EXPECT_EQ(bubble_children + 1, bubble_root->GetChildCount());
  EXPECT_EQ(browser_children + 1, browser_root->GetChildCount());
  EXPECT_EQ(nullptr,
            navigate(tooltip_fragment.Get(), NavigateDirection_Parent).Get());
  EXPECT_EQ(nullptr,
            navigate(tooltip_fragment.Get(), NavigateDirection_PreviousSibling)
                .Get());
  EXPECT_EQ(
      nullptr,
      navigate(tooltip_fragment.Get(), NavigateDirection_NextSibling).Get());
  sibling.CloseNow();
  tooltip.Show();
  EXPECT_EQ(bubble_children + 1, bubble_root->GetChildCount());
  EXPECT_EQ(bubble_provider.Get(),
            navigate(tooltip_fragment.Get(), NavigateDirection_Parent).Get());
  tooltip.CloseNow();
  EXPECT_EQ(bubble_children, bubble_root->GetChildCount());
  bubble.CloseNow();
  EXPECT_EQ(browser_children, browser_root->GetChildCount());
  browser.CloseNow();
}

TEST_F(DesktopWindowTreeHostWinTest, NativeChildPopupAccessibilityPreserved) {
  // Widget parenting: browser -> native_child -> tooltip.
  // HWND ownership: browser -> tooltip; native_child shares browser's HWND.
  Widget browser;
  HWND browser_hwnd = InitTestWidget(
      browser, CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                            Widget::InitParams::TYPE_WINDOW));
  auto* browser_root = ui::AXPlatformNode::FromNativeViewAccessible(
                           browser.GetRootView()->GetNativeViewAccessible())
                           ->GetDelegate();
  const size_t initial_children = browser_root->GetChildCount();
  auto native_child = std::unique_ptr<Widget>(CreateChildNativeWidgetWithParent(
      &browser, Widget::InitParams::CLIENT_OWNS_WIDGET));
  native_child->Show();

  Widget tooltip;
  auto params = CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                             Widget::InitParams::TYPE_TOOLTIP);
  params.parent = native_child->GetNativeWindow();
  HWND tooltip_hwnd = InitTestWidget(tooltip, std::move(params));
  ASSERT_EQ(browser_hwnd, ::GetWindow(tooltip_hwnd, GW_OWNER));
  ASSERT_EQ(native_child.get(), tooltip.parent());
  ASSERT_FALSE(Widget::GetAllOwnedWidgets(native_child->GetNativeView())
                   .contains(&tooltip));
  // Preserve both native_child and tooltip in browser's root-view child list.
  EXPECT_EQ(initial_children + 2, browser_root->GetChildCount());

  tooltip.CloseNow();
  native_child->CloseNow();
  EXPECT_EQ(initial_children, browser_root->GetChildCount());
  browser.CloseNow();
}

namespace {

WNDPROC g_original_wndproc = nullptr;

LRESULT CALLBACK DropWmDestroyWndProc(HWND hwnd,
                                      UINT message,
                                      WPARAM w_param,
                                      LPARAM l_param) {
  if (message == WM_DESTROY) {
    // Drop WM_DESTROY to simulate anomalous window destruction (such as from
    // third-party hooks or external subclassing) where WM_DESTROY is dropped
    // before WM_NCDESTROY is delivered.
    return 0;
  }
  return ::CallWindowProc(g_original_wndproc, hwnd, message, w_param, l_param);
}

}  // namespace

// Verifies that receiving WM_NCDESTROY without a preceding WM_DESTROY is safely
// handled and does not crash at CHECK(widget_destroying_handled_).
TEST_F(DesktopWindowTreeHostWinTest, MissingWmDestroyDoesNotCrash) {
  Widget widget;
  HWND widget_hwnd = InitTestWidget(
      widget, CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                           Widget::InitParams::TYPE_WINDOW));

  // Install a WndProc hook that intercepts and drops WM_DESTROY.
  g_original_wndproc = reinterpret_cast<WNDPROC>(
      ::SetWindowLongPtr(widget_hwnd, GWLP_WNDPROC,
                         reinterpret_cast<LONG_PTR>(&DropWmDestroyWndProc)));
  ASSERT_NE(g_original_wndproc, nullptr);

  // Destroying the window sends WM_DESTROY (dropped by our hook) followed by
  // WM_NCDESTROY. Ensure this cleanly destroys the widget without crashing.
  ::DestroyWindow(widget_hwnd);
  EXPECT_TRUE(widget.IsClosed());
  g_original_wndproc = nullptr;
}

TEST_F(DesktopWindowTreeHostWinTest, RestoresHiddenCursorOnCancelMode) {
  base::test::ScopedFeatureList feature_list(
      ::features::kHideCursorWhileTyping);

  WidgetAutoclosePtr widget(CreateTopLevelNativeWidget());
  widget->Show();

  aura::client::CursorClient* cursor_client =
      aura::client::GetCursorClient(widget->GetNativeWindow()->GetRootWindow());
  ASSERT_TRUE(cursor_client);
  EXPECT_TRUE(cursor_client->IsCursorVisible());
  EXPECT_NE(nullptr, ::GetCursor());

  // Hide the cursor.
  cursor_client->HideCursor();
  EXPECT_FALSE(cursor_client->IsCursorVisible());
  EXPECT_EQ(nullptr, ::GetCursor());

  // When a native dialog opens, the host receives WM_CANCELMODE and should
  // restore the cursor.
  ::SendMessage(widget->GetNativeWindow()->GetHost()->GetAcceleratedWidget(),
                WM_CANCELMODE, 0, 0);
  EXPECT_TRUE(cursor_client->IsCursorVisible());
  EXPECT_NE(nullptr, ::GetCursor());
}

TEST_F(DesktopWindowTreeHostWinTest,
       DoesNotRestoreHiddenCursorOnCancelModeWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(::features::kHideCursorWhileTyping);

  WidgetAutoclosePtr widget(CreateTopLevelNativeWidget());
  widget->Show();

  aura::client::CursorClient* cursor_client =
      aura::client::GetCursorClient(widget->GetNativeWindow()->GetRootWindow());
  ASSERT_TRUE(cursor_client);
  EXPECT_TRUE(cursor_client->IsCursorVisible());

  cursor_client->HideCursor();
  EXPECT_FALSE(cursor_client->IsCursorVisible());

  ::SendMessage(widget->GetNativeWindow()->GetHost()->GetAcceleratedWidget(),
                WM_CANCELMODE, 0, 0);
  EXPECT_FALSE(cursor_client->IsCursorVisible());
}

namespace {

// Subclasses `hwnd`'s window procedure for the lifetime of this object to
// count how many times `target_message` is received.
class ScopedWndProcMessageCounter {
 public:
  ScopedWndProcMessageCounter(HWND hwnd, UINT target_message)
      : hwnd_(hwnd), target_message_(target_message) {
    CHECK_EQ(instance_, nullptr);
    instance_ = this;
    original_wndproc_ = reinterpret_cast<WNDPROC>(::SetWindowLongPtr(
        hwnd_, GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(&ScopedWndProcMessageCounter::WndProc)));
  }

  ScopedWndProcMessageCounter(const ScopedWndProcMessageCounter&) = delete;
  ScopedWndProcMessageCounter& operator=(const ScopedWndProcMessageCounter&) =
      delete;

  ~ScopedWndProcMessageCounter() {
    if (::IsWindow(hwnd_) && original_wndproc_) {
      ::SetWindowLongPtr(hwnd_, GWLP_WNDPROC,
                         reinterpret_cast<LONG_PTR>(original_wndproc_));
    }
    instance_ = nullptr;
  }

  int count() const { return count_; }
  void reset() { count_ = 0; }

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd,
                                  UINT message,
                                  WPARAM w_param,
                                  LPARAM l_param) {
    if (instance_ && hwnd == instance_->hwnd_ &&
        message == instance_->target_message_) {
      ++instance_->count_;
    }
    return ::CallWindowProc(instance_->original_wndproc_, hwnd, message,
                            w_param, l_param);
  }

  static inline ScopedWndProcMessageCounter* instance_ = nullptr;
  const HWND hwnd_;
  const UINT target_message_;
  WNDPROC original_wndproc_ = nullptr;
  int count_ = 0;
};

class HostResizeCounter : public aura::WindowTreeHostObserver {
 public:
  explicit HostResizeCounter(aura::WindowTreeHost* host) {
    observation_.Observe(host);
  }

  void OnHostResized(aura::WindowTreeHost* host) override { ++count_; }

  int count() const { return count_; }
  void reset() { count_ = 0; }

 private:
  int count_ = 0;
  base::ScopedObservation<aura::WindowTreeHost, aura::WindowTreeHostObserver>
      observation_{this};
};

class ShowStateChangeCounter : public WidgetObserver {
 public:
  explicit ShowStateChangeCounter(Widget* widget) {
    observation_.Observe(widget);
  }

  // WidgetObserver:
  void OnWidgetShowStateChanged(Widget* widget) override { ++count_; }

  int count() const { return count_; }

 private:
  int count_ = 0;
  base::ScopedObservation<Widget, WidgetObserver> observation_{this};
};

}  // namespace

class DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest
    : public DesktopWindowTreeHostWinTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 protected:
  DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest() {
    feature_list_.InitWithFeatureStates(
        {{features::kSkipRedundantSendFrameChanged,
          skip_redundant_send_frame_changed()},
         {features::kSkipRedundantMaximizedFrameChange,
          skip_redundant_maximized_frame_change()}});
  }

  static bool skip_redundant_send_frame_changed() {
    return std::get<0>(GetParam());
  }

  static bool skip_redundant_maximized_frame_change() {
    return std::get<1>(GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    [](const auto& info) {
      return base::StrCat(
          {std::get<0>(info.param) ? "SkipRedundantSendFrameChanged_"
                                   : "NoSkipRedundantSendFrameChanged_",
           std::get<1>(info.param) ? "SkipRedundantMaximizedFrameChange"
                                   : "NoSkipRedundantMaximizedFrameChange"});
    });

// Verifies that observers are notified of a show state change that doesn't
// change the client area size, e.g. when maximizing a window whose client area
// already has the maximized size. Widget detects show state changes when it is
// notified of a client area size change.
TEST_P(DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest,
       ShowStateChangeWithoutClientSizeChange) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  HWND hwnd = InitTestWidget(widget, std::move(params));
  HWNDMessageHandler* handler =
      DesktopWindowTreeHostWinTestApi(static_cast<DesktopWindowTreeHostWin*>(
                                          widget.GetNativeWindow()->GetHost()))
          .GetHwndMessageHandler();

  widget.Maximize();
  ASSERT_TRUE(widget.IsMaximized());
  const gfx::Size maximized_client_size = handler->GetClientAreaBounds().size();
  widget.Restore();
  ASSERT_FALSE(widget.IsMaximized());

  // Resize the restored window so that its client area has the maximized size.
  const gfx::Size restored_client_size = handler->GetClientAreaBounds().size();
  RECT window_rect;
  ASSERT_TRUE(::GetWindowRect(hwnd, &window_rect));
  ::SetWindowPos(
      hwnd, nullptr, window_rect.left, window_rect.top,
      window_rect.right - window_rect.left + maximized_client_size.width() -
          restored_client_size.width(),
      window_rect.bottom - window_rect.top + maximized_client_size.height() -
          restored_client_size.height(),
      SWP_NOZORDER | SWP_NOACTIVATE);
  ASSERT_FALSE(widget.IsMaximized());
  ASSERT_EQ(handler->GetClientAreaBounds().size(), maximized_client_size);

  // Maximize the widget. Its client area size doesn't change, since it already
  // has the maximized size. Verify that observers are notified of the show
  // state change.
  ShowStateChangeCounter show_state_change_counter(&widget);
  widget.Maximize();
  ASSERT_TRUE(widget.IsMaximized());
  ASSERT_EQ(handler->GetClientAreaBounds().size(), maximized_client_size);
  EXPECT_EQ(show_state_change_counter.count(), 1);

  // Minimize and restore a frameless widget whose client area is already empty.
  // Verify that observers are notified of the show state changes even though
  // the client area size remains 0x0.
  Widget frameless_widget;
  Widget::InitParams frameless_params =
      CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                   Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  frameless_params.bounds = gfx::Rect(100, 100, 0, 0);
  InitTestWidget(frameless_widget, std::move(frameless_params));
  ASSERT_TRUE(frameless_widget.GetClientAreaBoundsInScreen().size().IsEmpty());

  ShowStateChangeCounter frameless_show_state_counter(&frameless_widget);
  frameless_widget.Minimize();
  ASSERT_TRUE(frameless_widget.IsMinimized());
  EXPECT_EQ(frameless_show_state_counter.count(), 1);

  frameless_widget.Restore();
  ASSERT_FALSE(frameless_widget.IsMinimized());
  EXPECT_EQ(frameless_show_state_counter.count(), 2);
}

// Verifies that WM_DISPLAYCHANGE and WM_SETTINGCHANGE(SPI_SETWORKAREA) only
// cause a frame change and client size notification for maximized windows when
// kSkipRedundantSendFrameChanged is enabled (unless
// kSkipRedundantMaximizedFrameChange is also enabled), and for all windows
// otherwise.
TEST_P(DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest,
       SkipRedundantSendFrameChangedOnDisplayAndSettingChange) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  HWND hwnd = InitTestWidget(widget, std::move(params));
  ASSERT_FALSE(widget.IsMaximized());

  ScopedWndProcMessageCounter nc_calc_counter(hwnd, WM_NCCALCSIZE);
  HostResizeCounter resize_counter(widget.GetNativeWindow()->GetHost());

  // OnDisplayChange() (which ignores WM_DISPLAYCHANGE's parameters) and
  // OnSettingChange(SPI_SETWORKAREA) only call SendFrameChanged() to update
  // auto-hide taskbar adjustments, which never apply to non-maximized windows.
  // So SendFrameChanged() is redundant on any such message, and skipped when
  // kSkipRedundantSendFrameChanged is enabled.
  ::SendMessage(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_send_frame_changed() ? 0 : 1);
  EXPECT_EQ(resize_counter.count(),
            skip_redundant_send_frame_changed() ? 0 : 1);

  nc_calc_counter.reset();
  resize_counter.reset();
  ::SendMessage(hwnd, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_send_frame_changed() ? 0 : 1);
  EXPECT_EQ(resize_counter.count(),
            skip_redundant_send_frame_changed() ? 0 : 1);

  // For a maximized window with a system-drawn frame, OnNCCalcSize() lets
  // Windows compute the client area instead of applying auto-hide taskbar
  // adjustments, so SendFrameChanged() is skipped when
  // kSkipRedundantMaximizedFrameChange is enabled.
  widget.Maximize();
  ASSERT_TRUE(widget.IsMaximized());

  nc_calc_counter.reset();
  ::SendMessage(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);

  nc_calc_counter.reset();
  ::SendMessage(hwnd, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);
}

// Verifies that a size constraints change that doesn't change GWL_STYLE only
// causes a frame change when kSkipRedundantSendFrameChanged is disabled, and
// that GWL_STYLE changes are always applied.
TEST_P(DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest,
       SkipRedundantSendFrameChangedOnSizeConstraintsChanged) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  HWND hwnd = InitTestWidget(widget, std::move(params));
  widget.widget_delegate()->SetCanResize(true);
  widget.OnSizeConstraintsChanged();

  ScopedWndProcMessageCounter nc_calc_counter(hwnd, WM_NCCALCSIZE);
  HostResizeCounter resize_counter(widget.GetNativeWindow()->GetHost());

  // OnSizeConstraintsChanged() calls SendFrameChanged() when GWL_STYLE doesn't
  // change, unless the feature is enabled.
  widget.OnSizeConstraintsChanged();
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_send_frame_changed() ? 0 : 1);
  EXPECT_EQ(resize_counter.count(),
            skip_redundant_send_frame_changed() ? 0 : 1);

  // Changes to GWL_STYLE are always applied.
  nc_calc_counter.reset();
  widget.widget_delegate()->SetCanResize(false);
  EXPECT_EQ(nc_calc_counter.count(), 1);
  EXPECT_EQ(::GetWindowLong(hwnd, GWL_STYLE) & WS_THICKFRAME, 0);
}

// Verifies that a frame change that doesn't change the client area size only
// notifies the delegate when kSkipRedundantSendFrameChanged is disabled, and
// that actual client area size changes are always notified.
TEST_P(DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest,
       SkipRedundantClientSizeChanged) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  InitTestWidget(widget, std::move(params));

  HWNDMessageHandler* handler =
      DesktopWindowTreeHostWinTestApi(static_cast<DesktopWindowTreeHostWin*>(
                                          widget.GetNativeWindow()->GetHost()))
          .GetHwndMessageHandler();
  HostResizeCounter resize_counter(widget.GetNativeWindow()->GetHost());

  // SendFrameChanged() notifies the delegate of a client size change even when
  // the client area size is unchanged, unless the feature is enabled.
  handler->SendFrameChanged();
  EXPECT_EQ(resize_counter.count(),
            skip_redundant_send_frame_changed() ? 0 : 1);

  // Actual client area size changes are always notified.
  resize_counter.reset();
  widget.SetBounds(gfx::Rect(100, 100, 300, 300));
  EXPECT_EQ(resize_counter.count(), 1);
}

namespace {

// Returns cached auto-hide taskbar edges, and lets tests simulate the
// asynchronous refresh of the cache.
class AutohideEdgesTestViewsDelegate : public TestViewsDelegate {
 public:
  // TestViewsDelegate:
  int GetAppbarAutohideEdges(HMONITOR monitor,
                             base::OnceClosure callback) override {
    callback_ = std::move(callback);
    return edges_;
  }

  // Changes the cached edges, without running the callback.
  void set_edges(int edges) { edges_ = edges; }

  // Simulates a refresh of the cache that returns `edges`. Like
  // ChromeViewsDelegate, runs the callback if the edges changed.
  void RefreshEdges(int edges) {
    const bool changed = edges != edges_;
    edges_ = edges;
    if (changed && callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  int edges_ = EDGE_BOTTOM;
  base::OnceClosure callback_;
};

}  // namespace

class DesktopWindowTreeHostWinSkipRedundantMaximizedFrameChangeTest
    : public DesktopWindowTreeHostWinTest,
      public testing::WithParamInterface<bool> {
 protected:
  DesktopWindowTreeHostWinSkipRedundantMaximizedFrameChangeTest() {
    feature_list_.InitWithFeatureState(
        features::kSkipRedundantMaximizedFrameChange,
        skip_redundant_maximized_frame_change());
  }

  // DesktopWindowTreeHostWinTest:
  std::unique_ptr<TestViewsDelegate> CreateTestViewsDelegate() override {
    return std::make_unique<AutohideEdgesTestViewsDelegate>();
  }

  static bool skip_redundant_maximized_frame_change() { return GetParam(); }

  AutohideEdgesTestViewsDelegate* views_delegate() {
    return static_cast<AutohideEdgesTestViewsDelegate*>(test_views_delegate());
  }

  // Initializes `widget` as a maximized window with a custom frame, to which
  // OnNCCalcSize() applies auto-hide taskbar adjustments.
  HWND InitMaximizedWidget(Widget& widget) {
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    params.bounds = gfx::Rect(100, 100, 200, 200);
    widget.set_frame_type(Widget::FrameType::kForceCustom);
    HWND hwnd = InitTestWidget(widget, std::move(params));
    widget.Maximize();
    return hwnd;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    DesktopWindowTreeHostWinSkipRedundantMaximizedFrameChangeTest,
    testing::Bool(),
    [](const auto& info) { return info.param ? "Enabled" : "Disabled"; });

// Verifies that WM_DISPLAYCHANGE and WM_SETTINGCHANGE(SPI_SETWORKAREA) only
// cause a frame change for a maximized window when
// kSkipRedundantMaximizedFrameChange is disabled, if the auto-hide taskbar
// edges match those already applied on Maximize().
TEST_P(DesktopWindowTreeHostWinSkipRedundantMaximizedFrameChangeTest,
       UnchangedAutohideEdges) {
  Widget widget;
  HWND hwnd = InitMaximizedWidget(widget);
  ASSERT_TRUE(widget.IsMaximized());

  // InitMaximizedWidget() already applied the initial EDGE_BOTTOM adjustments.
  ScopedWndProcMessageCounter nc_calc_counter(hwnd, WM_NCCALCSIZE);
  ::SendMessage(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);

  nc_calc_counter.reset();
  ::SendMessage(hwnd, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);
}

// Verifies that WM_DISPLAYCHANGE and WM_SETTINGCHANGE(SPI_SETWORKAREA) cause a
// frame change for a maximized window when the cached auto-hide taskbar edges
// differ from the applied ones.
TEST_P(DesktopWindowTreeHostWinSkipRedundantMaximizedFrameChangeTest,
       ChangedCachedAutohideEdges) {
  Widget widget;
  HWND hwnd = InitMaximizedWidget(widget);
  ASSERT_TRUE(widget.IsMaximized());

  ScopedWndProcMessageCounter nc_calc_counter(hwnd, WM_NCCALCSIZE);
  HostResizeCounter resize_counter(widget.GetNativeWindow()->GetHost());
  views_delegate()->set_edges(ViewsDelegate::EDGE_LEFT);
  ::SendMessage(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  EXPECT_EQ(nc_calc_counter.count(), 1);
  EXPECT_EQ(resize_counter.count(), 1);

  // Test an identical WM_DISPLAYCHANGE without any change to the edges.
  nc_calc_counter.reset();
  ::SendMessage(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);

  nc_calc_counter.reset();
  resize_counter.reset();
  views_delegate()->set_edges(ViewsDelegate::EDGE_TOP);
  ::SendMessage(hwnd, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
  EXPECT_EQ(nc_calc_counter.count(), 1);
  EXPECT_EQ(resize_counter.count(), 1);

  // Test an identical WM_SETTINGCHANGE without any change to the edges.
  nc_calc_counter.reset();
  ::SendMessage(hwnd, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);
}

// Verifies that a maximized window gets a frame change when the auto-hide
// taskbar edges change after WM_DISPLAYCHANGE or
// WM_SETTINGCHANGE(SPI_SETWORKAREA), once the cache is refreshed.
TEST_P(DesktopWindowTreeHostWinSkipRedundantMaximizedFrameChangeTest,
       RefreshedAutohideEdges) {
  Widget widget;
  HWND hwnd = InitMaximizedWidget(widget);
  ASSERT_TRUE(widget.IsMaximized());

  ScopedWndProcMessageCounter nc_calc_counter(hwnd, WM_NCCALCSIZE);
  HostResizeCounter resize_counter(widget.GetNativeWindow()->GetHost());
  ::SendMessage(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);

  nc_calc_counter.reset();
  resize_counter.reset();
  views_delegate()->RefreshEdges(ViewsDelegate::EDGE_LEFT);
  EXPECT_EQ(nc_calc_counter.count(), 1);
  EXPECT_EQ(resize_counter.count(), 1);

  nc_calc_counter.reset();
  ::SendMessage(hwnd, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
  EXPECT_EQ(nc_calc_counter.count(),
            skip_redundant_maximized_frame_change() ? 0 : 1);

  nc_calc_counter.reset();
  resize_counter.reset();
  views_delegate()->RefreshEdges(ViewsDelegate::EDGE_TOP);
  EXPECT_EQ(nc_calc_counter.count(), 1);
  EXPECT_EQ(resize_counter.count(), 1);
}

// Verifies that WM_DISPLAYCHANGE runs CheckForMonitorChange() for a maximized
// window, updating the compositor's display color spaces if the nearest display
// changed.
TEST_P(DesktopWindowTreeHostWinSkipRedundantSendFrameChangedTest,
       DisplayChangeChecksForMonitorChangeWhenMaximized) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  HWND hwnd = InitTestWidget(widget, std::move(params));
  widget.Maximize();
  ASSERT_TRUE(widget.IsMaximized());

  aura::WindowTreeHost* host = widget.GetNativeWindow()->GetHost();
  ui::Compositor* compositor = host->compositor();
  const gfx::DisplayColorSpaces display_color_spaces =
      display::Screen::Get()
          ->GetDisplayNearestWindow(host->window())
          .GetColorSpaces();
  const gfx::DisplayColorSpaces stale_color_spaces(
      gfx::ColorSpace::CreateDisplayP3D65());
  ASSERT_NE(stale_color_spaces, display_color_spaces);
  compositor->SetDisplayColorSpaces(stale_color_spaces);
  // Simulate a change of the nearest display.
  DesktopWindowTreeHostWinTestApi(static_cast<DesktopWindowTreeHostWin*>(host))
      .ResetLastNearestDisplayForTesting();

  ::SendMessage(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
  EXPECT_EQ(compositor->display_color_spaces(), display_color_spaces);
}

TEST_F(DesktopWindowTreeHostWinTest, WindowTargeterReturnsHTTransparent) {
  for (Widget::InitParams::Type type :
       {Widget::InitParams::TYPE_POPUP,
        Widget::InitParams::TYPE_WINDOW_FRAMELESS}) {
    Widget widget;
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET, type);
    params.bounds = gfx::Rect(100, 100, 200, 200);
    widget.Init(std::move(params));
    widget.Show();

    aura::Window* content = widget.GetNativeWindow();
    ASSERT_TRUE(content);
    auto targeter = std::make_unique<aura::WindowTargeter>();
    targeter->SetInsets(gfx::Insets::TLBR(40, 16, 16, 16));
    content->SetEventTargeter(std::move(targeter));

    HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
    ASSERT_TRUE(hwnd);

    auto hit_test_client_point = [hwnd](int client_x, int client_y) -> LRESULT {
      POINT pt = {client_x, client_y};
      ::ClientToScreen(hwnd, &pt);
      return ::SendMessage(hwnd, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
    };

    EXPECT_EQ(HTTRANSPARENT, hit_test_client_point(100, 20));
    EXPECT_EQ(HTTRANSPARENT, hit_test_client_point(8, 100));
    EXPECT_EQ(HTTRANSPARENT, hit_test_client_point(192, 100));
    EXPECT_EQ(HTTRANSPARENT, hit_test_client_point(100, 192));
    EXPECT_EQ(HTCLIENT, hit_test_client_point(100, 100));
  }
}

TEST_F(DesktopWindowTreeHostWinTest,
       WindowTargeterReturnsHTTransparentForWindowWithNonClientView) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  widget.Init(std::move(params));
  widget.Show();

  aura::Window* content = widget.GetNativeWindow();
  ASSERT_TRUE(content);
  auto targeter = std::make_unique<aura::WindowTargeter>();
  targeter->SetInsets(gfx::Insets::TLBR(40, 16, 16, 16));
  content->SetEventTargeter(std::move(targeter));

  HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_TRUE(hwnd);

  // A point in the client area but inside the targeter's insets is
  // transparent, even though the window has a NonClientView.
  POINT pt = {100, 20};
  ::ClientToScreen(hwnd, &pt);
  EXPECT_EQ(HTTRANSPARENT,
            ::SendMessage(hwnd, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y)));
}

TEST_F(DesktopWindowTreeHostWinTest,
       WindowTargeterDoesNotAffectNativeFrameHitTest) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 200, 200);
  widget.Init(std::move(params));
  widget.Show();

  HWND hwnd = widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_TRUE(hwnd);

  // Find a point on the native frame, just left of the client area.
  RECT window_rect;
  ::GetWindowRect(hwnd, &window_rect);
  POINT client_origin = {0, 0};
  ::ClientToScreen(hwnd, &client_origin);
  ASSERT_LT(window_rect.left, client_origin.x)
      << "Test requires a window with a native frame.";
  POINT pt = {window_rect.left, client_origin.y + 100};

  const LRESULT expected =
      ::SendMessage(hwnd, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
  ASSERT_NE(HTTRANSPARENT, expected);

  aura::Window* content = widget.GetNativeWindow();
  ASSERT_TRUE(content);
  content->SetEventTargeter(std::make_unique<aura::WindowTargeter>());

  EXPECT_EQ(expected,
            ::SendMessage(hwnd, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y)));
}

TEST_F(DesktopWindowTreeHostWinTest,
       SetAspectRatioResetsWhenEmptyAndIgnoresInvalid) {
  Widget widget;
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100, 400, 200);
  widget.Init(std::move(params));
  widget.Show();

  DesktopWindowTreeHostWin* host_win = static_cast<DesktopWindowTreeHostWin*>(
      widget.GetNativeWindow()->GetHost());
  DesktopWindowTreeHost* host = host_win;
  HWNDMessageHandler* handler =
      DesktopWindowTreeHostWinTestApi(host_win).GetHwndMessageHandler();
  HWND hwnd = handler->hwnd();

  auto send_sizing = [hwnd](const gfx::Rect& proposed) {
    RECT rect = proposed.ToRECT();
    ::SendMessage(hwnd, WM_SIZING, WMSZ_BOTTOMRIGHT,
                  reinterpret_cast<LPARAM>(&rect));
    return gfx::Rect(rect);
  };

  // Initially resizing is unconstrained.
  constexpr gfx::Rect kSquareRect(100, 100, 400, 400);
  EXPECT_EQ(kSquareRect, send_sizing(kSquareRect));

  // Setting a 2:1 aspect ratio constrains interactive WM_SIZING resizes.
  constexpr gfx::SizeF kAspectRatio(2.0f, 1.0f);
  host->SetAspectRatio(kAspectRatio, gfx::Size());
  const gfx::Rect expected_bounds = widget.GetWindowBoundsInScreen();
  const gfx::Rect constrained_rect = send_sizing(kSquareRect);
  ASSERT_NE(kSquareRect, constrained_rect);

  // Non-positive and non-finite ratios must be ignored without crashing or
  // modifying/clearing the active aspect ratio, both via
  // DesktopWindowTreeHostWin and directly on HWNDMessageHandler.
  gfx::SizeF nan_size(1.0f, 1.0f);
  nan_size.InvScale(std::numeric_limits<float>::quiet_NaN());
  for (const gfx::SizeF& invalid_size : {
           gfx::SizeF(std::numeric_limits<float>::infinity(), 1.0f),
           gfx::SizeF(1.0f, std::numeric_limits<float>::infinity()),
           gfx::SizeF(std::numeric_limits<float>::infinity(),
                      std::numeric_limits<float>::infinity()),
           nan_size,
       }) {
    host->SetAspectRatio(invalid_size, gfx::Size());
    EXPECT_EQ(expected_bounds, widget.GetWindowBoundsInScreen());
    EXPECT_EQ(constrained_rect, send_sizing(kSquareRect));
  }

  handler->SetAspectRatio(0.0f, gfx::Size());
  handler->SetAspectRatio(-1.0f, gfx::Size());
  handler->SetAspectRatio(std::numeric_limits<float>::quiet_NaN(), gfx::Size());
  handler->SetAspectRatio(std::numeric_limits<float>::infinity(), gfx::Size());
  EXPECT_EQ(expected_bounds, widget.GetWindowBoundsInScreen());
  EXPECT_EQ(constrained_rect, send_sizing(kSquareRect));

  // Empty sizes must not trigger CHECKs or divide by zero, must not resize the
  // window, and must reset the aspect ratio constraint.
  for (const gfx::SizeF& empty_size :
       {gfx::SizeF(), gfx::SizeF(0.0f, 100.0f), gfx::SizeF(100.0f, 0.0f)}) {
    host->SetAspectRatio(kAspectRatio, gfx::Size());
    ASSERT_EQ(constrained_rect, send_sizing(kSquareRect));

    host->SetAspectRatio(empty_size, gfx::Size());
    EXPECT_EQ(expected_bounds, widget.GetWindowBoundsInScreen());
    EXPECT_EQ(kSquareRect, send_sizing(kSquareRect));
  }

  // Passing std::nullopt directly to HWNDMessageHandler also resets.
  host->SetAspectRatio(kAspectRatio, gfx::Size());
  ASSERT_EQ(constrained_rect, send_sizing(kSquareRect));
  handler->SetAspectRatio(std::nullopt, gfx::Size());
  EXPECT_EQ(expected_bounds, widget.GetWindowBoundsInScreen());
  EXPECT_EQ(kSquareRect, send_sizing(kSquareRect));
}

class DesktopWindowTreeHostWinFractionalScaleTest : public DesktopWidgetTest {
 public:
  void SetUp() override {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
        ::switches::kForceDeviceScaleFactor, "1.5");
    display::win::ScreenWin::ResetFallbackScreenForTesting();
    DesktopWidgetTest::SetUp();
  }

  void TearDown() override {
    DesktopWidgetTest::TearDown();
    display::win::ScreenWin::ResetFallbackScreenForTesting();
    display::Display::ResetForceDeviceScaleFactorForTesting();
  }

 private:
  base::test::ScopedCommandLine scoped_command_line_;
};

// A native frame window is sized by its client area. Clamping its bounds to the
// minimum size used to round the minimum window size to DIP and back, which
// left the client area a pixel or two larger than the minimum at fractional
// scale factors.
TEST_F(DesktopWindowTreeHostWinFractionalScaleTest,
       SetBoundsClampsToMinimumSizeInPixels) {
  // 301.5x151.5 pixels at 1.5x, so the client area cannot be smaller than
  // 302x152 pixels.
  constexpr gfx::Size kMinimumSize(201, 101);
  TestDesktopWidgetDelegate delegate;
  auto* contents = new StaticSizedView(kMinimumSize);
  contents->set_minimum_size(kMinimumSize);
  delegate.set_contents_view(contents);
  delegate.InitWidget(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                                   Widget::InitParams::TYPE_WINDOW));
  Widget* widget = delegate.GetWidget();
  widget->Show();
  if (!widget->ShouldUseNativeFrame()) {
    GTEST_SKIP() << "Only a native frame window is sized by its client area.";
  }

  // Too small, at an origin that is not a whole number of pixels.
  widget->SetBounds(gfx::Rect(101, 101, 50, 50));

  EXPECT_EQ(gfx::Size(302, 152),
            widget->GetNativeWindow()->GetHost()->GetBoundsInPixels().size());
}

TEST_F(DesktopWindowTreeHostWinTest, SecuritySurfaceStaysAboveOtherTopmost) {
  Widget owner_widget;
  Widget::InitParams owner_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  owner_params.bounds = gfx::Rect(100, 100, 400, 400);
  owner_widget.Init(std::move(owner_params));
  owner_widget.Show();
  HWND owner_hwnd =
      owner_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();

  Widget security_widget;
  Widget::InitParams security_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  security_params.native_widget = new DesktopNativeWidgetAura(&security_widget);
  security_params.parent = owner_widget.GetNativeView();
  security_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  security_params.accept_events = false;
  security_params.activatable = Widget::InitParams::Activatable::kNo;
  security_params.bounds = gfx::Rect(150, 150, 200, 100);
  security_widget.Init(std::move(security_params));
  security_widget.Show();
  HWND security_hwnd =
      security_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_NE(security_hwnd, owner_hwnd);

  // Context-only topmost UI element (e.g. a tooltip) created and shown after
  // the security surface must stack below it.
  Widget tooltip_widget;
  Widget::InitParams tooltip_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_TOOLTIP);
  tooltip_params.native_widget = new DesktopNativeWidgetAura(&tooltip_widget);
  tooltip_params.context = owner_widget.GetNativeView();
  tooltip_params.z_order = ui::ZOrderLevel::kFloatingUIElement;
  tooltip_params.accept_events = false;
  tooltip_params.activatable = Widget::InitParams::Activatable::kNo;
  tooltip_params.bounds = gfx::Rect(150, 150, 200, 100);
  tooltip_widget.Init(std::move(tooltip_params));
  tooltip_widget.Show();
  HWND tooltip_hwnd =
      tooltip_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_NE(tooltip_hwnd, owner_hwnd);
  ASSERT_NE(tooltip_hwnd, security_hwnd);

  EXPECT_TRUE(security_widget.IsStackedAbove(tooltip_widget.GetNativeView()));
  EXPECT_FALSE(tooltip_widget.IsStackedAbove(security_widget.GetNativeView()));

  // A floating window must stay below the security surface on show,
  // StackAtTop(), and Activate().
  Widget floating_widget;
  Widget::InitParams floating_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  floating_params.z_order = ui::ZOrderLevel::kFloatingWindow;
  floating_params.bounds = gfx::Rect(150, 150, 200, 200);
  floating_widget.Init(std::move(floating_params));
  floating_widget.Show();
  EXPECT_TRUE(security_widget.IsStackedAbove(floating_widget.GetNativeView()));

  floating_widget.StackAtTop();
  EXPECT_TRUE(security_widget.IsStackedAbove(floating_widget.GetNativeView()));

  floating_widget.Activate();
  EXPECT_TRUE(security_widget.IsStackedAbove(floating_widget.GetNativeView()));

  // Promoting a normal window to kFloatingWindow must keep it topmost while
  // still below the security surface, and demoting back to kNormal must clear
  // WS_EX_TOPMOST.
  Widget promoted_widget;
  Widget::InitParams promoted_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  promoted_params.bounds = gfx::Rect(160, 160, 200, 200);
  promoted_widget.Init(std::move(promoted_params));
  promoted_widget.Show();

  promoted_widget.SetZOrderLevel(ui::ZOrderLevel::kFloatingWindow);
  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow, promoted_widget.GetZOrderLevel());
  EXPECT_TRUE(security_widget.IsStackedAbove(promoted_widget.GetNativeView()));
  EXPECT_TRUE(promoted_widget.IsStackedAbove(owner_widget.GetNativeView()));

  promoted_widget.SetZOrderLevel(ui::ZOrderLevel::kNormal);
  EXPECT_EQ(ui::ZOrderLevel::kNormal, promoted_widget.GetZOrderLevel());
  HWND promoted_hwnd =
      promoted_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  EXPECT_EQ(0, ::GetWindowLong(promoted_hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST);
}

TEST_F(DesktopWindowTreeHostWinTest,
       SecuritySurfaceReShownStaysAboveTopmostWidget) {
  Widget owner_widget;
  Widget::InitParams owner_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  owner_params.bounds = gfx::Rect(100, 100, 400, 400);
  owner_widget.Init(std::move(owner_params));
  owner_widget.Show();
  HWND owner_hwnd =
      owner_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();

  Widget security_widget;
  Widget::InitParams security_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  security_params.native_widget = new DesktopNativeWidgetAura(&security_widget);
  security_params.context = owner_widget.GetNativeView();
  security_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  security_params.accept_events = false;
  security_params.activatable = Widget::InitParams::Activatable::kNo;
  security_params.bounds = gfx::Rect(150, 150, 200, 100);
  security_widget.Init(std::move(security_params));
  security_widget.Show();
  HWND security_hwnd =
      security_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_NE(security_hwnd, owner_hwnd);
  security_widget.Hide();

  Widget floating_widget;
  Widget::InitParams floating_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_TOOLTIP);
  floating_params.native_widget = new DesktopNativeWidgetAura(&floating_widget);
  floating_params.context = owner_widget.GetNativeView();
  floating_params.z_order = ui::ZOrderLevel::kFloatingUIElement;
  floating_params.accept_events = false;
  floating_params.activatable = Widget::InitParams::Activatable::kNo;
  floating_params.bounds = gfx::Rect(150, 150, 200, 100);
  floating_widget.Init(std::move(floating_params));
  floating_widget.Show();
  ASSERT_TRUE(floating_widget.IsStackedAbove(security_widget.GetNativeView()));

  // Re-showing the hidden non-activatable security surface via ShowInactive()
  // (SW_SHOWNOACTIVATE) must raise it above topmost windows shown while it was
  // hidden.
  security_widget.ShowInactive();
  EXPECT_TRUE(security_widget.IsStackedAbove(floating_widget.GetNativeView()));

  // Re-showing a topmost non-security widget via ShowInactive() must also keep
  // it below the security surface.
  floating_widget.Hide();
  floating_widget.ShowInactive();
  EXPECT_TRUE(security_widget.IsStackedAbove(floating_widget.GetNativeView()));
}

TEST_F(DesktopWindowTreeHostWinTest,
       PromoteToFloatingWhenSecuritySurfaceIsOnlyTopmost) {
  Widget owner_widget;
  Widget::InitParams owner_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  owner_params.bounds = gfx::Rect(100, 100, 400, 400);
  owner_widget.Init(std::move(owner_params));
  owner_widget.Show();

  Widget security_widget;
  Widget::InitParams security_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  security_params.native_widget = new DesktopNativeWidgetAura(&security_widget);
  security_params.parent = owner_widget.GetNativeView();
  security_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  security_params.activatable = Widget::InitParams::Activatable::kNo;
  security_params.bounds = gfx::Rect(150, 150, 200, 100);
  security_widget.Init(std::move(security_params));
  security_widget.Show();

  Widget promoted_widget;
  Widget::InitParams promoted_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  promoted_params.bounds = gfx::Rect(160, 160, 200, 200);
  promoted_widget.Init(std::move(promoted_params));
  promoted_widget.Show();

  promoted_widget.SetZOrderLevel(ui::ZOrderLevel::kFloatingWindow);
  HWND promoted_hwnd =
      promoted_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  EXPECT_NE(0, ::GetWindowLong(promoted_hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST);
  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow, promoted_widget.GetZOrderLevel());
  EXPECT_TRUE(security_widget.IsStackedAbove(promoted_widget.GetNativeView()));
  EXPECT_TRUE(promoted_widget.IsStackedAbove(owner_widget.GetNativeView()));
}

TEST_F(DesktopWindowTreeHostWinTest,
       MultipleSecuritySurfacesPreserveRelativeOrder) {
  Widget owner_widget;
  Widget::InitParams owner_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  owner_params.bounds = gfx::Rect(100, 100, 400, 400);
  owner_widget.Init(std::move(owner_params));
  owner_widget.Show();
  HWND owner_hwnd =
      owner_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();

  Widget security_parent;
  Widget::InitParams parent_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  parent_params.native_widget = new DesktopNativeWidgetAura(&security_parent);
  parent_params.parent = owner_widget.GetNativeView();
  parent_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  parent_params.activatable = Widget::InitParams::Activatable::kNo;
  parent_params.bounds = gfx::Rect(150, 150, 200, 100);
  security_parent.Init(std::move(parent_params));
  security_parent.Show();
  HWND parent_hwnd =
      security_parent.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_NE(parent_hwnd, owner_hwnd);

  Widget security_child;
  Widget::InitParams child_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  child_params.native_widget = new DesktopNativeWidgetAura(&security_child);
  child_params.parent = security_parent.GetNativeView();
  child_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  child_params.activatable = Widget::InitParams::Activatable::kNo;
  child_params.bounds = gfx::Rect(170, 170, 150, 80);
  security_child.Init(std::move(child_params));
  security_child.Show();
  HWND child_hwnd =
      security_child.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_NE(child_hwnd, parent_hwnd);

  ASSERT_TRUE(security_child.IsStackedAbove(security_parent.GetNativeView()));

  Widget tooltip_widget;
  Widget::InitParams tooltip_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_TOOLTIP);
  tooltip_params.native_widget = new DesktopNativeWidgetAura(&tooltip_widget);
  tooltip_params.context = owner_widget.GetNativeView();
  tooltip_params.z_order = ui::ZOrderLevel::kFloatingUIElement;
  tooltip_params.accept_events = false;
  tooltip_params.activatable = Widget::InitParams::Activatable::kNo;
  tooltip_params.bounds = gfx::Rect(150, 150, 200, 100);
  tooltip_widget.Init(std::move(tooltip_params));
  tooltip_widget.Show();

  EXPECT_TRUE(security_child.IsStackedAbove(security_parent.GetNativeView()));
  EXPECT_TRUE(security_parent.IsStackedAbove(tooltip_widget.GetNativeView()));
}

TEST_F(DesktopWindowTreeHostWinTest,
       TooltipOwnedBySecuritySurfaceStaysAboveOwner) {
  Widget owner_widget;
  Widget::InitParams owner_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  owner_params.bounds = gfx::Rect(100, 100, 400, 400);
  owner_widget.Init(std::move(owner_params));
  owner_widget.Show();
  HWND owner_hwnd =
      owner_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();

  Widget security_widget;
  Widget::InitParams security_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  security_params.native_widget = new DesktopNativeWidgetAura(&security_widget);
  security_params.parent = owner_widget.GetNativeView();
  security_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  security_params.activatable = Widget::InitParams::Activatable::kNo;
  security_params.bounds = gfx::Rect(150, 150, 200, 100);
  security_widget.Init(std::move(security_params));
  security_widget.Show();
  HWND security_hwnd =
      security_widget.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_NE(security_hwnd, owner_hwnd);

  Widget owned_tooltip;
  Widget::InitParams tooltip_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_TOOLTIP);
  tooltip_params.native_widget = new DesktopNativeWidgetAura(&owned_tooltip);
  tooltip_params.context = security_widget.GetNativeView();
  tooltip_params.z_order = ui::ZOrderLevel::kFloatingUIElement;
  tooltip_params.accept_events = false;
  tooltip_params.activatable = Widget::InitParams::Activatable::kNo;
  tooltip_params.bounds = gfx::Rect(160, 160, 100, 50);
  owned_tooltip.Init(std::move(tooltip_params));
  owned_tooltip.Show();
  HWND tooltip_hwnd =
      owned_tooltip.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_EQ(security_hwnd, ::GetWindow(tooltip_hwnd, GW_OWNER));

  EXPECT_TRUE(owned_tooltip.IsStackedAbove(security_widget.GetNativeView()));
}

TEST_F(DesktopWindowTreeHostWinTest,
       TooltipOwnedBySecuritySurfaceWithMultipleSurfaces) {
  Widget lower_security;
  Widget::InitParams lower_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  lower_params.native_widget = new DesktopNativeWidgetAura(&lower_security);
  lower_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  lower_params.activatable = Widget::InitParams::Activatable::kNo;
  lower_params.bounds = gfx::Rect(150, 150, 200, 100);
  lower_security.Init(std::move(lower_params));
  lower_security.Show();
  HWND lower_hwnd =
      lower_security.GetNativeWindow()->GetHost()->GetAcceleratedWidget();

  Widget upper_security;
  Widget::InitParams upper_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_POPUP);
  upper_params.native_widget = new DesktopNativeWidgetAura(&upper_security);
  upper_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  upper_params.activatable = Widget::InitParams::Activatable::kNo;
  upper_params.bounds = gfx::Rect(160, 160, 200, 100);
  upper_security.Init(std::move(upper_params));
  upper_security.Show();
  HWND upper_hwnd =
      upper_security.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_TRUE(upper_security.IsStackedAbove(lower_security.GetNativeView()));

  // A tooltip owned by the upper security surface must stay above its owner
  // without pulling the upper surface behind the lower one.
  Widget upper_tooltip;
  Widget::InitParams upper_tooltip_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_TOOLTIP);
  upper_tooltip_params.native_widget =
      new DesktopNativeWidgetAura(&upper_tooltip);
  upper_tooltip_params.context = upper_security.GetNativeView();
  upper_tooltip_params.z_order = ui::ZOrderLevel::kFloatingUIElement;
  upper_tooltip_params.accept_events = false;
  upper_tooltip_params.activatable = Widget::InitParams::Activatable::kNo;
  upper_tooltip_params.bounds = gfx::Rect(170, 170, 100, 50);
  upper_tooltip.Init(std::move(upper_tooltip_params));
  upper_tooltip.Show();
  ASSERT_EQ(
      upper_hwnd,
      ::GetWindow(
          upper_tooltip.GetNativeWindow()->GetHost()->GetAcceleratedWidget(),
          GW_OWNER));
  EXPECT_TRUE(upper_tooltip.IsStackedAbove(upper_security.GetNativeView()));
  EXPECT_TRUE(upper_security.IsStackedAbove(lower_security.GetNativeView()));

  upper_tooltip.StackAtTop();
  EXPECT_TRUE(upper_tooltip.IsStackedAbove(upper_security.GetNativeView()));
  EXPECT_TRUE(upper_security.IsStackedAbove(lower_security.GetNativeView()));

  // A tooltip owned by the lower security surface must stay above its owner
  // while remaining below the unrelated upper security surface.
  Widget lower_tooltip;
  Widget::InitParams lower_tooltip_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_TOOLTIP);
  lower_tooltip_params.native_widget =
      new DesktopNativeWidgetAura(&lower_tooltip);
  lower_tooltip_params.context = lower_security.GetNativeView();
  lower_tooltip_params.z_order = ui::ZOrderLevel::kFloatingUIElement;
  lower_tooltip_params.accept_events = false;
  lower_tooltip_params.activatable = Widget::InitParams::Activatable::kNo;
  lower_tooltip_params.bounds = gfx::Rect(170, 170, 100, 50);
  lower_tooltip.Init(std::move(lower_tooltip_params));
  lower_tooltip.Show();
  HWND lower_tooltip_hwnd =
      lower_tooltip.GetNativeWindow()->GetHost()->GetAcceleratedWidget();
  ASSERT_EQ(lower_hwnd, ::GetWindow(lower_tooltip_hwnd, GW_OWNER));
  EXPECT_TRUE(upper_security.IsStackedAbove(lower_tooltip.GetNativeView()));
  EXPECT_TRUE(lower_tooltip.IsStackedAbove(lower_security.GetNativeView()));

  // Raising `lower_tooltip` without raising its `kSecuritySurface` owner must
  // keep it below `upper_security` and above `lower_security`. (`StackAtTop()`
  // omits SWP_NOOWNERZORDER and raises `lower_security` itself above
  // `upper_security`.)
  ::SetWindowPos(lower_tooltip_hwnd, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  EXPECT_TRUE(upper_security.IsStackedAbove(lower_tooltip.GetNativeView()));
  EXPECT_TRUE(lower_tooltip.IsStackedAbove(lower_security.GetNativeView()));
}

TEST_F(DesktopWindowTreeHostWinTest,
       DemotedSecuritySurfaceDoesNotConstrainTopmost) {
  Widget security_widget;
  Widget::InitParams security_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  security_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  security_params.bounds = gfx::Rect(150, 150, 200, 100);
  security_widget.Init(std::move(security_params));
  security_widget.Show();

  security_widget.SetZOrderLevel(ui::ZOrderLevel::kNormal);
  EXPECT_EQ(ui::ZOrderLevel::kNormal, security_widget.GetZOrderLevel());

  Widget floating_widget;
  Widget::InitParams floating_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  floating_params.z_order = ui::ZOrderLevel::kFloatingWindow;
  floating_params.bounds = gfx::Rect(150, 150, 200, 100);
  floating_widget.Init(std::move(floating_params));
  floating_widget.Show();

  EXPECT_TRUE(floating_widget.IsStackedAbove(security_widget.GetNativeView()));

  // Demoting a security surface to kFloatingWindow while another security
  // surface is active must stack it below the remaining security surface.
  Widget remaining_security;
  Widget::InitParams remaining_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  remaining_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  remaining_params.bounds = gfx::Rect(150, 150, 200, 100);
  remaining_security.Init(std::move(remaining_params));
  remaining_security.Show();

  Widget demoted_security;
  Widget::InitParams demoted_params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  demoted_params.z_order = ui::ZOrderLevel::kSecuritySurface;
  demoted_params.bounds = gfx::Rect(160, 160, 200, 100);
  demoted_security.Init(std::move(demoted_params));
  demoted_security.Show();
  ASSERT_TRUE(
      demoted_security.IsStackedAbove(remaining_security.GetNativeView()));

  demoted_security.SetZOrderLevel(ui::ZOrderLevel::kFloatingWindow);
  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow,
            demoted_security.GetZOrderLevel());
  EXPECT_TRUE(
      remaining_security.IsStackedAbove(demoted_security.GetNativeView()));
}

}  // namespace test
}  // namespace views
