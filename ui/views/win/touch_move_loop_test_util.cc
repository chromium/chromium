// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/win/touch_move_loop_test_util.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"

namespace views::test {
namespace {

void OnTouchDownMessage(UINT touch_down_msg,
                        MSG* msg,
                        bool is_remove,
                        ScopedThreadLeftButtonDown* lbutton) {
  if (msg->message == touch_down_msg) {
    ::SetMessageExtraInfo(kTouchMessageExtraInfo);
    if (is_remove) {
      lbutton->Set(true);
    }
  }
}

}  // namespace

ScopedThreadLeftButtonDown::ScopedThreadLeftButtonDown(bool down) {
  CHECK(::GetKeyboardState(saved_state_));
  Set(down);
}

ScopedThreadLeftButtonDown::~ScopedThreadLeftButtonDown() {
  CHECK(::SetKeyboardState(saved_state_));
}

void ScopedThreadLeftButtonDown::Set(bool down) {
  // High-order bit indicates a pressed key in `::GetKeyboardState()` and
  // `::SetKeyboardState()`.
  constexpr BYTE kKeyDownBit = 0x80;
  BYTE state[256] = {};
  CHECK(::GetKeyboardState(state));
  state[VK_LBUTTON] = down ? (state[VK_LBUTTON] | kKeyDownBit)
                           : (state[VK_LBUTTON] & ~kKeyDownBit);
  CHECK(::SetKeyboardState(state));
}

// static
ScopedGetMessageHook* ScopedGetMessageHook::inst_ = nullptr;

ScopedGetMessageHook::ScopedGetMessageHook(MessageCallback on_message)
    : on_message_(std::move(on_message)),
      saved_extra_info_(::GetMessageExtraInfo()) {
  CHECK(!inst_);
  inst_ = this;
  hook_ = ::SetWindowsHookEx(WH_GETMESSAGE, &HookProc, nullptr,
                             ::GetCurrentThreadId());
  CHECK(hook_);
}

ScopedGetMessageHook::ScopedGetMessageHook(UINT touch_down_msg)
    : ScopedGetMessageHook(
          base::BindRepeating(&OnTouchDownMessage, touch_down_msg)) {}

ScopedGetMessageHook::~ScopedGetMessageHook() {
  CHECK_EQ(inst_, this);
  ::UnhookWindowsHookEx(hook_);
  ::SetMessageExtraInfo(saved_extra_info_);
  inst_ = nullptr;
}

// static
LRESULT CALLBACK ScopedGetMessageHook::HookProc(int code,
                                                WPARAM w_param,
                                                LPARAM l_param) {
  if (inst_ && code == HC_ACTION &&
      (w_param == PM_NOREMOVE || w_param == PM_REMOVE) && inst_->on_message_) {
    MessageCallback callback = inst_->on_message_;
    callback.Run(reinterpret_cast<MSG*>(l_param), w_param == PM_REMOVE,
                 &inst_->lbutton_guard_);
  }
  return ::CallNextHookEx(nullptr, code, w_param, l_param);
}

bool PopMsg(UINT msg, HWND hwnd, MSG* out) {
  if (out) {
    *out = {};
  }
  MSG local = {};
  if (::PeekMessage(&local, hwnd, msg, msg, PM_REMOVE) == FALSE) {
    return false;
  }
  if (local.message != msg) {
    if (local.message == WM_QUIT) {
      ::PostQuitMessage(static_cast<int>(local.wParam));
    }
    return false;
  }
  if (out) {
    *out = local;
  }
  return true;
}

}  // namespace views::test
