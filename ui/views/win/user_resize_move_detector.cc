// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/win/user_resize_move_detector.h"

#include "base/check_op.h"
#include "ui/views/win/hwnd_message_handler_delegate.h"

namespace views {

namespace {

int g_move_resize_loop_count = 0;

}  // namespace

UserResizeMoveDetector::UserResizeMoveDetector(
    HWNDMessageHandlerDelegate* hwnd_delegate)
    : hwnd_delegate_(hwnd_delegate) {}

UserResizeMoveDetector::~UserResizeMoveDetector() {
  Reset();
}

void UserResizeMoveDetector::OnEnterSizeMove() {
  if (state_ == State::kNotResizing) {
    state_ = State::kInSizeMove;
    // The native modal size/move loop is on the stack from here until
    // `WM_EXITSIZEMOVE` or window teardown.
    ++g_move_resize_loop_count;
  }
}

void UserResizeMoveDetector::OnSizing() {
  if (state_ == State::kInSizeMove) {
    state_ = State::kInSizing;
    hwnd_delegate_->HandleBeginUserResize();
  }
}

void UserResizeMoveDetector::OnMoving() {
  if (state_ == State::kInSizeMove) {
    state_ = State::kInMoving;
    hwnd_delegate_->HandleBeginUserDrag();
  }
}

void UserResizeMoveDetector::OnExitSizeMove() {
  const State prev_state = state_;
  Reset();
  if (!hwnd_delegate_) {
    return;
  }
  if (prev_state == State::kInSizing) {
    hwnd_delegate_->HandleEndUserResize();
  } else if (prev_state == State::kInMoving) {
    hwnd_delegate_->HandleEndUserDrag();
  }
}

void UserResizeMoveDetector::Reset() {
  if (state_ != State::kNotResizing) {
    state_ = State::kNotResizing;
    --g_move_resize_loop_count;
    CHECK_GE(g_move_resize_loop_count, 0);
  }
}

// static
bool UserResizeMoveDetector::InMoveResizeLoop() {
  return g_move_resize_loop_count > 0;
}

}  // namespace views
