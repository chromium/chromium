// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/win/touch_move_loop_promoter.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <memory>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/threading/thread_local.h"
#include "ui/events/event_utils.h"
#include "ui/gfx/win/msg_util.h"

namespace views {
namespace {

bool IsLeftButtonDown() {
  return (::GetKeyState(VK_LBUTTON) & 0x8000) != 0;
}

bool IsLeftButtonPressMessage(UINT message) {
  return message == WM_LBUTTONDOWN || message == WM_NCLBUTTONDOWN ||
         message == WM_LBUTTONDBLCLK || message == WM_NCLBUTTONDBLCLK;
}

bool IsCurrentThreadWindow(HWND window) {
  return window && ::IsWindow(window) &&
         ::GetWindowThreadProcessId(window, nullptr) == ::GetCurrentThreadId();
}

bool AreContactWindowsAlive(
    const TouchMoveLoopPromoter::ActiveContact& contact) {
  return ::IsWindow(contact.source_hwnd) && ::IsWindow(contact.pointer_hwnd);
}

gfx::Point GetScreenPointForMouseMessage(HWND window,
                                         UINT message,
                                         LPARAM l_param,
                                         POINT fallback_screen_pt) {
  POINT screen_pt = {CR_GET_X_LPARAM(l_param), CR_GET_Y_LPARAM(l_param)};
  // Non-client press messages already carry screen coordinates in `l_param`;
  // only client-area presses need conversion.
  if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
    if (!window || !::ClientToScreen(window, &screen_pt)) {
      return gfx::Point(fallback_screen_pt.x, fallback_screen_pt.y);
    }
  }
  return gfx::Point(screen_pt.x, screen_pt.y);
}

}  // namespace

struct TouchMoveLoopPromoter::PromotionState {
  STACK_ALLOCATED();

 public:
  bool IsAwaitingPromotion() const { return !outcome; }

  void Abort(TouchMousePromotionOutcome abort_outcome) {
    if (!outcome) {
      outcome = abort_outcome;
    }
  }

  HWND target_hwnd = nullptr;
  HWND source_hwnd = nullptr;
  HWND pointer_hwnd = nullptr;
  uint32_t pointer_id = 0;
  std::optional<TouchMousePromotionOutcome> outcome;
};

TouchMoveLoopPromoter::ScopedDispatch::ScopedDispatch(
    TouchMoveLoopPromoter& promoter,
    DispatchFrame frame)
    : promoter_(promoter), frame_(frame) {
  promoter_.PushDispatch(this);
}

TouchMoveLoopPromoter::ScopedDispatch::~ScopedDispatch() {
  promoter_.PopDispatch(this);
}

TouchMoveLoopPromoter::TouchMoveLoopPromoter() = default;

TouchMoveLoopPromoter::~TouchMoveLoopPromoter() {
  CHECK_EQ(top_dispatch_, nullptr);
  CHECK_EQ(active_promotion_, nullptr);
}

// static
TouchMoveLoopPromoter& TouchMoveLoopPromoter::GetForCurrentThread() {
  static base::NoDestructor<
      base::ThreadLocalOwnedPointer<TouchMoveLoopPromoter>>
      tls_promoter;
  if (!tls_promoter->Get()) {
    tls_promoter->Set(std::make_unique<TouchMoveLoopPromoter>());
  }
  return *tls_promoter->Get();
}

// static
bool TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
    TouchMousePromotionOutcome outcome) {
  switch (outcome) {
    case TouchMousePromotionOutcome::kAlreadyPromoted:
    case TouchMousePromotionOutcome::kNoActiveTouchPointer:
    case TouchMousePromotionOutcome::kSkippedFeatureDisabled:
    case TouchMousePromotionOutcome::kPromotedAfterFlush:
      return true;
    case TouchMousePromotionOutcome::kNotPromotedAfterFlush:
    case TouchMousePromotionOutcome::kAbortedPointerEnded:
    case TouchMousePromotionOutcome::kAbortedCanceled:
    case TouchMousePromotionOutcome::kAbortedWindowDestroyed:
      return false;
  }
}

bool TouchMoveLoopPromoter::IsPromoting() const {
  return active_promotion_ != nullptr;
}

bool TouchMoveLoopPromoter::HasPendingPromotion() const {
  return !IsLeftButtonDown() && primary_contact_ &&
         AreContactWindowsAlive(*primary_contact_);
}

std::optional<TouchMoveLoopPromoter::ActiveContact>
TouchMoveLoopPromoter::GetActivePrimaryContact() const {
  return primary_contact_;
}

bool TouchMoveLoopPromoter::IsActivePrimaryPointer(uint32_t pointer_id) const {
  return primary_contact_ && primary_contact_->pointer_id == pointer_id;
}

void TouchMoveLoopPromoter::SetPrimaryContact(ActiveContact contact) {
  primary_contact_ = contact;
}

void TouchMoveLoopPromoter::OnPointerEnded(uint32_t pointer_id) {
  if (IsActivePrimaryPointer(pointer_id)) {
    primary_contact_.reset();
  }
  for (ScopedDispatch* dispatch = top_dispatch_; dispatch;
       dispatch = dispatch->prev_) {
    if (dispatch->frame_.pointer_id == pointer_id) {
      dispatch->ended_ = true;
    }
  }
  if (active_promotion_ && active_promotion_->pointer_id == pointer_id) {
    active_promotion_->Abort(TouchMousePromotionOutcome::kAbortedPointerEnded);
  }
}

void TouchMoveLoopPromoter::OnPrimaryPointerDown() {
  primary_contact_.reset();
  for (ScopedDispatch* dispatch = top_dispatch_; dispatch;
       dispatch = dispatch->prev_) {
    dispatch->ended_ = true;
  }
  if (active_promotion_) {
    active_promotion_->Abort(TouchMousePromotionOutcome::kAbortedPointerEnded);
  }
}

void TouchMoveLoopPromoter::OnWindowClosedOrDestroyed(HWND window) {
  if (!window) {
    return;
  }
  if (primary_contact_ && (primary_contact_->source_hwnd == window ||
                           primary_contact_->pointer_hwnd == window)) {
    primary_contact_.reset();
  }
  for (ScopedDispatch* dispatch = top_dispatch_; dispatch;
       dispatch = dispatch->prev_) {
    if (dispatch->frame_.source_hwnd == window ||
        dispatch->frame_.dispatch_hwnd == window) {
      dispatch->ended_ = true;
    }
  }
  if (!active_promotion_) {
    return;
  }
  if (active_promotion_->target_hwnd == window) {
    active_promotion_->Abort(
        TouchMousePromotionOutcome::kAbortedWindowDestroyed);
  } else if (active_promotion_->source_hwnd == window ||
             active_promotion_->pointer_hwnd == window) {
    active_promotion_->Abort(TouchMousePromotionOutcome::kAbortedPointerEnded);
  }
}

void TouchMoveLoopPromoter::OnCompetingModalLoopEntered() {
  if (active_promotion_) {
    active_promotion_->Abort(TouchMousePromotionOutcome::kAbortedCanceled);
  }
}

void TouchMoveLoopPromoter::OnCancelMode(HWND window) {
  if (active_promotion_ && active_promotion_->target_hwnd == window) {
    active_promotion_->Abort(TouchMousePromotionOutcome::kAbortedCanceled);
  }
}

bool TouchMoveLoopPromoter::ShouldPreventMouseActivate(UINT mouse_msg) const {
  return active_promotion_ && active_promotion_->IsAwaitingPromotion() &&
         IsLeftButtonPressMessage(mouse_msg);
}

TouchMoveLoopPromoter::PromotionResult TouchMoveLoopPromoter::Promote(
    HWND target_hwnd,
    ActiveContact contact,
    base::FunctionRef<bool()> is_target_alive) {
  CHECK(!active_promotion_);

  PromotionState state;
  state.target_hwnd = target_hwnd;
  state.source_hwnd = contact.source_hwnd;
  state.pointer_hwnd = contact.pointer_hwnd;
  state.pointer_id = contact.pointer_id;
  base::AutoReset<PromotionState*> active_promotion(&active_promotion_, &state);

  const auto is_pointer_alive = [this, &contact]() {
    return IsActivePrimaryPointer(contact.pointer_id) &&
           AreContactWindowsAlive(contact);
  };
  const auto abort_target_destroyed = [this, &contact]() -> PromotionResult {
    if (!AreContactWindowsAlive(contact)) {
      OnPointerEnded(contact.pointer_id);
    }
    return {TouchMousePromotionOutcome::kAbortedWindowDestroyed, std::nullopt};
  };

  // Forward any in-flight primary pointer update directly to `DefWindowProc()`
  // so Windows queues the promoted left-button press before `SC_MOVE` starts.
  if (ScopedDispatch* dispatch = FindUnforwardedUpdate(contact.pointer_id)) {
    if (IsCurrentThreadWindow(dispatch->frame_.dispatch_hwnd)) {
      dispatch->forwarded_ = true;
      if (const DefWindowProcCallback test_callback =
              def_window_proc_for_testing_) {
        test_callback.Run(dispatch->frame_.dispatch_hwnd,
                          dispatch->frame_.message, dispatch->frame_.w_param,
                          dispatch->frame_.l_param);
      } else {
        ::DefWindowProc(dispatch->frame_.dispatch_hwnd,
                        dispatch->frame_.message, dispatch->frame_.w_param,
                        dispatch->frame_.l_param);
      }
    }
  }

  if (!is_target_alive()) {
    return abort_target_destroyed();
  }
  if (state.IsAwaitingPromotion()) {
    if (!is_pointer_alive()) {
      OnPointerEnded(contact.pointer_id);
      state.Abort(TouchMousePromotionOutcome::kAbortedPointerEnded);
    } else if (IsLeftButtonDown()) {
      state.outcome = TouchMousePromotionOutcome::kPromotedAfterFlush;
    }
  }

  std::optional<gfx::Point> promoted_pos;

  // Non-destructively scan left-button press messages with `PM_NOREMOVE` first
  // so physical mouse clicks remain untouched in the queue in chronological
  // order. Only a touch-signed earliest press is removed with `PM_REMOVE` to
  // update thread `GetKeyState(VK_LBUTTON)` before `SC_MOVE`.
  //
  // TODO(crbug.com/595336244): Evaluate promotion outcome.
  // TODO(crbug.com/595715170): Use Windows 11 `EnterMoveSizeLoop()` for touch
  // window drags.
  if (state.IsAwaitingPromotion()) {
    constexpr std::array<UINT, 4> kLeftButtonPressMessages = {
        WM_LBUTTONDOWN, WM_NCLBUTTONDOWN, WM_LBUTTONDBLCLK, WM_NCLBUTTONDBLCLK};

    struct PeekedPress {
      UINT message = 0;
      DWORD time = 0;
      bool is_from_touch = false;
    };
    std::optional<PeekedPress> earliest_press;

    for (UINT press_msg : kLeftButtonPressMessages) {
      MSG msg = {};
      const bool found = ::PeekMessage(&msg, nullptr, press_msg, press_msg,
                                       PM_NOREMOVE) != FALSE;
      if (!is_target_alive()) {
        return abort_target_destroyed();
      }
      if (found && msg.message == WM_QUIT) {
        // `PM_NOREMOVE` leaves `WM_QUIT` pending in the queue.
        state.Abort(TouchMousePromotionOutcome::kAbortedCanceled);
        break;
      }
      if (!state.IsAwaitingPromotion()) {
        break;
      }
      if (!is_pointer_alive()) {
        OnPointerEnded(contact.pointer_id);
        state.Abort(TouchMousePromotionOutcome::kAbortedPointerEnded);
        break;
      }
      if (!found) {
        continue;
      }
      // Capture touch extra info immediately while `GetMessageExtraInfo()`
      // reflects this peeked message. Break exact tick ties conservatively in
      // favor of physical mouse clicks so a physical click queued in the same
      // tick is not bypassed by a touch press.
      const bool is_from_touch = ui::IsMouseEventFromTouch(msg.message);
      const int32_t time_diff =
          earliest_press ? static_cast<int32_t>(msg.time - earliest_press->time)
                         : -1;
      if (!earliest_press || time_diff < 0 ||
          (time_diff == 0 && earliest_press->is_from_touch && !is_from_touch)) {
        earliest_press = PeekedPress{msg.message, msg.time, is_from_touch};
      }
    }

    if (state.IsAwaitingPromotion() && earliest_press) {
      if (!earliest_press->is_from_touch) {
        // Leave the physical mouse click in the queue so `MessagePumpForUI`
        // dispatches it in order with normal activation.
        state.Abort(TouchMousePromotionOutcome::kNotPromotedAfterFlush);
      } else {
        MSG msg = {};
        const bool removed =
            ::PeekMessage(&msg, nullptr, earliest_press->message,
                          earliest_press->message, PM_REMOVE) != FALSE;
        if (removed && msg.message == WM_QUIT) {
          ::PostQuitMessage(static_cast<int>(msg.wParam));
          state.Abort(TouchMousePromotionOutcome::kAbortedCanceled);
        }
        if (removed && msg.message != WM_QUIT && state.IsAwaitingPromotion() &&
            ui::IsMouseEventFromTouch(msg.message) && IsLeftButtonDown()) {
          state.outcome = TouchMousePromotionOutcome::kPromotedAfterFlush;
          promoted_pos = GetScreenPointForMouseMessage(msg.hwnd, msg.message,
                                                       msg.lParam, msg.pt);
        }
      }
    }
  }

  if (!is_target_alive()) {
    return abort_target_destroyed();
  }
  if (state.IsAwaitingPromotion()) {
    if (!is_pointer_alive()) {
      OnPointerEnded(contact.pointer_id);
      state.outcome = TouchMousePromotionOutcome::kAbortedPointerEnded;
    } else {
      state.outcome = TouchMousePromotionOutcome::kNotPromotedAfterFlush;
    }
  } else if (state.outcome == TouchMousePromotionOutcome::kPromotedAfterFlush &&
             !is_pointer_alive()) {
    OnPointerEnded(contact.pointer_id);
    state.outcome = TouchMousePromotionOutcome::kAbortedPointerEnded;
  }

  if (state.outcome != TouchMousePromotionOutcome::kPromotedAfterFlush &&
      !AreContactWindowsAlive(contact)) {
    OnPointerEnded(contact.pointer_id);
  }

  const TouchMousePromotionOutcome final_outcome = *state.outcome;
  return {final_outcome,
          final_outcome == TouchMousePromotionOutcome::kPromotedAfterFlush
              ? promoted_pos
              : std::nullopt};
}

base::ScopedClosureRunner TouchMoveLoopPromoter::SetDefWindowProcForTesting(
    DefWindowProcCallback callback) {
  CHECK_IS_TEST();
  CHECK(!def_window_proc_for_testing_);
  def_window_proc_for_testing_ = std::move(callback);
  return base::ScopedClosureRunner(base::BindOnce(
      [](base::WeakPtr<TouchMoveLoopPromoter> promoter) {
        if (promoter) {
          promoter->def_window_proc_for_testing_.Reset();
        }
      },
      weak_factory_.GetWeakPtr()));
}

void TouchMoveLoopPromoter::PushDispatch(ScopedDispatch* dispatch) {
  dispatch->prev_ = top_dispatch_;
  top_dispatch_ = dispatch;
}

void TouchMoveLoopPromoter::PopDispatch(ScopedDispatch* dispatch) {
  CHECK_EQ(top_dispatch_, dispatch);
  top_dispatch_ = dispatch->prev_;
  dispatch->prev_ = nullptr;
}

TouchMoveLoopPromoter::ScopedDispatch*
TouchMoveLoopPromoter::FindUnforwardedUpdate(uint32_t pointer_id) const {
  for (ScopedDispatch* dispatch = top_dispatch_; dispatch;
       dispatch = dispatch->prev_) {
    if (dispatch->frame_.pointer_id == pointer_id &&
        dispatch->frame_.is_update && !dispatch->forwarded_ &&
        !dispatch->ended_) {
      return dispatch;
    }
  }
  return nullptr;
}

}  // namespace views
