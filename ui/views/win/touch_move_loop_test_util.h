// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_WIN_TOUCH_MOVE_LOOP_TEST_UTIL_H_
#define UI_VIEWS_WIN_TOUCH_MOVE_LOOP_TEST_UTIL_H_

#include <windows.h>

#include "base/functional/callback.h"

namespace views::test {

// Public MSDN touch signature returned by `::GetMessageExtraInfo()`
// (`MOUSEEVENTF_FROMTOUCH`, `0xFF515700 | 0x80`).
inline constexpr LPARAM kTouchMessageExtraInfo = 0xFF515780;

// Saves thread keyboard state, updates `VK_LBUTTON`, and restores on exit.
class ScopedThreadLeftButtonDown {
 public:
  explicit ScopedThreadLeftButtonDown(bool down);

  ScopedThreadLeftButtonDown(const ScopedThreadLeftButtonDown&) = delete;
  ScopedThreadLeftButtonDown& operator=(const ScopedThreadLeftButtonDown&) =
      delete;

  ~ScopedThreadLeftButtonDown();

  void Set(bool down);

 private:
  BYTE saved_state_[256] = {};
};

// `WH_GETMESSAGE` hook modeling Win32 `PM_NOREMOVE` vs `PM_REMOVE` behavior:
// sets `::GetMessageExtraInfo()` on both peeks, and updates thread `VK_LBUTTON`
// only when `is_remove` is true.
class ScopedGetMessageHook {
 public:
  using MessageCallback = base::RepeatingCallback<
      void(MSG*, bool is_remove, ScopedThreadLeftButtonDown*)>;

  explicit ScopedGetMessageHook(MessageCallback on_message);
  explicit ScopedGetMessageHook(UINT touch_down_msg);

  ScopedGetMessageHook(const ScopedGetMessageHook&) = delete;
  ScopedGetMessageHook& operator=(const ScopedGetMessageHook&) = delete;

  ~ScopedGetMessageHook();

 private:
  static LRESULT CALLBACK HookProc(int code, WPARAM w_param, LPARAM l_param);

  static ScopedGetMessageHook* inst_;
  ScopedThreadLeftButtonDown lbutton_guard_{/*down=*/false};
  MessageCallback on_message_;
  const LPARAM saved_extra_info_;
  HHOOK hook_ = nullptr;
};

// Removes a queued `msg` matching `hwnd` without consuming an unrelated
// `WM_QUIT` message. When `out` is non-null, `*out` is default-initialized if
// `msg` was not found.
bool PopMsg(UINT msg, HWND hwnd = nullptr, MSG* out = nullptr);

}  // namespace views::test

#endif  // UI_VIEWS_WIN_TOUCH_MOVE_LOOP_TEST_UTIL_H_
