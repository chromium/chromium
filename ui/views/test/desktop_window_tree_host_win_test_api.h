// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_TEST_DESKTOP_WINDOW_TREE_HOST_WIN_TEST_API_H_
#define UI_VIEWS_TEST_DESKTOP_WINDOW_TREE_HOST_WIN_TEST_API_H_

#include <windows.h>

#include "base/auto_reset.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/native_ui_types.h"

namespace aura {
class WindowTreeHost;
}

namespace ui {
class AXSystemCaretWin;
}

namespace views {

class DesktopWindowTreeHostWin;
class HWNDMessageHandler;

namespace test {

// A wrapper of DesktopWindowTreeHostWin to access private members for testing.
class DesktopWindowTreeHostWinTestApi {
 public:
  explicit DesktopWindowTreeHostWinTestApi(DesktopWindowTreeHostWin* host);

  DesktopWindowTreeHostWinTestApi(const DesktopWindowTreeHostWinTestApi&) =
      delete;
  DesktopWindowTreeHostWinTestApi& operator=(
      const DesktopWindowTreeHostWinTestApi&) = delete;

  ~DesktopWindowTreeHostWinTestApi();

  void EnsureAXSystemCaretCreated();
  ui::AXSystemCaretWin* GetAXSystemCaret();
  gfx::NativeViewAccessible GetNativeViewAccessible();

  HWNDMessageHandler* GetHwndMessageHandler();

  HWND GetHWND() const;

  LRESULT SimulatePenEventForTesting(UINT message,
                                     UINT32 pointer_id,
                                     POINTER_PEN_INFO pointer_pen_info);

  // Like SimulatePenEventForTesting(), but for touch. Returns whether the
  // message was marked handled.
  bool SimulateTouchEventForTesting(
      UINT message,
      UINT32 pointer_id,
      LPARAM l_param,
      const POINTER_TOUCH_INFO& pointer_touch_info);

  using SendMouseEventCallback =
      base::RepeatingCallback<void(const gfx::Point& screen_point, int flags)>;
  void SetSendMouseEventCallbackForTesting(SendMouseEventCallback callback);

  using TouchPromotionDefWindowProcCallback =
      base::RepeatingCallback<void(HWND, UINT, WPARAM, LPARAM)>;
  [[nodiscard]] static base::ScopedClosureRunner
  SetTouchPromotionDefWindowProcForTesting(
      TouchPromotionDefWindowProcCallback callback);
  // Forces `HWNDMessageHandler`'s client-area pen-active state to `false` until
  // the returned `base::AutoReset<bool>` is destroyed.
  [[nodiscard]] static base::AutoReset<bool>
  ResetPenActiveInClientAreaForTesting();

  void SimulateMoveLoopMouseUpForTesting();

  void SetMockCursorPositionForTesting(const gfx::Point& position);

  void SetRemoteSessionForTesting(bool is_remote);

  // Resets the display that CheckForMonitorChange() last saw.
  void ResetLastNearestDisplayForTesting();

 private:
  DesktopWindowTreeHostWin* host() const;

  base::WeakPtr<aura::WindowTreeHost> host_;
};

}  // namespace test
}  // namespace views

#endif  // UI_VIEWS_TEST_DESKTOP_WINDOW_TREE_HOST_WIN_TEST_API_H_
