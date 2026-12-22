// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/test/desktop_window_tree_host_win_test_api.h"

#include <utility>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_win.h"
#include "ui/views/win/hwnd_message_handler.h"
#include "ui/views/win/touch_move_loop_promoter.h"

namespace views {
namespace test {

DesktopWindowTreeHostWinTestApi::DesktopWindowTreeHostWinTestApi(
    DesktopWindowTreeHostWin* host)
    : host_(host ? host->GetWeakPtr() : nullptr) {}

DesktopWindowTreeHostWinTestApi::~DesktopWindowTreeHostWinTestApi() = default;

void DesktopWindowTreeHostWinTestApi::EnsureAXSystemCaretCreated() {
  host()->message_handler_->OnCaretBoundsChanged(nullptr);
}

ui::AXSystemCaretWin* DesktopWindowTreeHostWinTestApi::GetAXSystemCaret() {
  return host()->message_handler_->ax_system_caret_.get();
}

gfx::NativeViewAccessible
DesktopWindowTreeHostWinTestApi::GetNativeViewAccessible() {
  return host()->GetNativeViewAccessible();
}

HWNDMessageHandler* DesktopWindowTreeHostWinTestApi::GetHwndMessageHandler() {
  return host()->message_handler_.get();
}

HWND DesktopWindowTreeHostWinTestApi::GetHWND() const {
  return host()->GetHWND();
}

void DesktopWindowTreeHostWinTestApi::SetMockCursorPositionForTesting(
    const gfx::Point& position) {
  GetHwndMessageHandler()->mock_cursor_position_ = position;
}

void DesktopWindowTreeHostWinTestApi::ResetLastNearestDisplayForTesting() {
  host()->last_nearest_display_ = display::Display();
}

void DesktopWindowTreeHostWinTestApi::SetRemoteSessionForTesting(
    bool is_remote) {
  host()->remote_session_for_testing_ = is_remote;
}

LRESULT DesktopWindowTreeHostWinTestApi::SimulatePenEventForTesting(
    UINT message,
    UINT32 pointer_id,
    POINTER_PEN_INFO pointer_pen_info) {
  CHECK_IS_TEST();
  HWNDMessageHandler* handler = host()->message_handler_.get();
  HWNDMessageHandler::ScopedMessageHandlingDepth scoped_depth(
      handler->msg_handler_weak_factory_.GetWeakPtr());
  if (!handler->CanDispatchEvent()) {
    return 0;
  }
  // Mirror `HWNDMessageHandler::OnPointerEvent()`: `WM_POINTERCAPTURECHANGED`
  // breaks to unhandled (returning `-1`), and `WM_NCPOINTER*` rewrites
  // `PT_PEN` to `PT_TOUCH` where `::GetPointerTouchInfo()` fails for a pen
  // pointer ID and returns `-1`.
  if (HWNDMessageHandler::PreparePointerEventDispatch(message, PT_PEN) !=
          PT_PEN ||
      message == WM_POINTERCAPTURECHANGED) {
    return -1;
  }
  const BOOL old_msg_handled = handler->msg_handled_;
  handler->SetMsgHandled(TRUE);
  const LRESULT result =
      handler->HandlePointerEventTypePen(message, pointer_id, pointer_pen_info);
  if (!handler->IsDestroyed()) {
    handler->msg_handled_ = old_msg_handled;
  }
  return result;
}

bool DesktopWindowTreeHostWinTestApi::SimulateTouchEventForTesting(
    UINT message,
    UINT32 pointer_id,
    LPARAM l_param,
    const POINTER_TOUCH_INFO& pointer_touch_info) {
  CHECK_IS_TEST();
  HWNDMessageHandler* handler = host()->message_handler_.get();
  HWNDMessageHandler::ScopedMessageHandlingDepth scoped_depth(
      handler->msg_handler_weak_factory_.GetWeakPtr());
  if (!handler->CanDispatchEvent()) {
    return false;
  }
  const BOOL old_msg_handled = handler->msg_handled_;
  handler->SetMsgHandled(TRUE);
  // For `WM_NCPOINTER*` messages, `HIWORD(w_param)` is a hit-test code
  // rather than `POINTER_MESSAGE_FLAG_*`.
  const WORD hi_word =
      (message == WM_NCPOINTERDOWN || message == WM_NCPOINTERUP ||
       message == WM_NCPOINTERUPDATE)
          ? HTCAPTION
          : static_cast<WORD>(pointer_touch_info.pointerInfo.pointerFlags &
                              0xFFFF);
  const WPARAM w_param = MAKEWPARAM(pointer_id, hi_word);
  handler->HandlePointerEventTypeTouch(message, w_param, l_param,
                                       pointer_touch_info);
  if (handler->IsDestroyed()) {
    return true;
  }
  const bool handled = handler->msg_handled_ != FALSE;
  handler->msg_handled_ = old_msg_handled;
  return handled;
}

void DesktopWindowTreeHostWinTestApi::SetSendMouseEventCallbackForTesting(
    SendMouseEventCallback callback) {
  host()->send_mouse_event_callback_for_testing_ = std::move(callback);
}

// static
base::ScopedClosureRunner
DesktopWindowTreeHostWinTestApi::SetTouchPromotionDefWindowProcForTesting(
    TouchPromotionDefWindowProcCallback callback) {
  return TouchMoveLoopPromoter::GetForCurrentThread()
      .SetDefWindowProcForTesting(std::move(callback));
}

// static
base::AutoReset<bool>
DesktopWindowTreeHostWinTestApi::ResetPenActiveInClientAreaForTesting() {
  CHECK_IS_TEST();
  return base::AutoReset<bool>(
      &HWNDMessageHandler::is_pen_active_in_client_area_, false);
}

void DesktopWindowTreeHostWinTestApi::SimulateMoveLoopMouseUpForTesting() {
  CHECK_IS_TEST();
  HWNDMessageHandler* handler = host()->message_handler_.get();
  CHECK(handler->move_loop_got_mouse_up_);
  *handler->move_loop_got_mouse_up_ = true;
}

DesktopWindowTreeHostWin* DesktopWindowTreeHostWinTestApi::host() const {
  CHECK(host_);
  return static_cast<DesktopWindowTreeHostWin*>(host_.get());
}

}  // namespace test
}  // namespace views
