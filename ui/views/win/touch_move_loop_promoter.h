// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_WIN_TOUCH_MOVE_LOOP_PROMOTER_H_
#define UI_VIEWS_WIN_TOUCH_MOVE_LOOP_PROMOTER_H_

#include <stdint.h>

#include <optional>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/stack_allocated.h"
#include "base/memory/weak_ptr.h"
#include "base/win/windows_types.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/views_export.h"

namespace views {

// Outcome of the touch-to-mouse promotion attempt performed by
// `HWNDMessageHandler::RunMoveLoop()` before sending `SC_MOVE`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(TouchMousePromotionOutcome)
enum class TouchMousePromotionOutcome {
  kAlreadyPromoted = 0,
  kNoActiveTouchPointer = 1,
  kSkippedFeatureDisabled = 2,
  kPromotedAfterFlush = 3,
  kNotPromotedAfterFlush = 4,
  kAbortedPointerEnded = 5,
  // Covers `WM_QUIT` dequeued during promotion, `WM_CANCELMODE` during
  // `::ReleaseCapture()` or promotion, competing native
  // size/move/menu/drag-drop loops, ineligible target windows
  // (`IsFullscreen()`, disabled, or minimized) when
  // `WaitForTouchMousePromotion` is enabled, and re-entrant `RunMoveLoop()`
  // calls while promotion is active.
  kAbortedCanceled = 6,
  kAbortedWindowDestroyed = 7,
  kMaxValue = kAbortedWindowDestroyed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:TouchMousePromotionOutcome)

// Coordinates Windows touch-to-mouse promotion for touch-initiated `SC_MOVE`
// move loops on the UI thread. Tracks the active primary touch contact across
// windows and in-flight pointer dispatches, flushes unforwarded updates to
// `DefWindowProc()`, and performs a non-blocking `PeekMessage()` scan for a
// queued promoted left-button press.
class VIEWS_EXPORT TouchMoveLoopPromoter {
 public:
  using DefWindowProcCallback =
      base::RepeatingCallback<void(HWND, UINT, WPARAM, LPARAM)>;

  struct ActiveContact {
    uint32_t pointer_id = 0;
    HWND source_hwnd = nullptr;
    HWND pointer_hwnd = nullptr;
  };

  struct DispatchFrame {
    HWND source_hwnd = nullptr;
    HWND dispatch_hwnd = nullptr;
    UINT message = 0;
    WPARAM w_param = 0;
    LPARAM l_param = 0;
    uint32_t pointer_id = 0;
    bool is_update = false;
  };

  // Links a primary touch dispatch frame onto `promoter`'s active stack for the
  // lifetime of a `HandlePointerEventTypeTouch()` invocation.
  class VIEWS_EXPORT ScopedDispatch {
    STACK_ALLOCATED();

   public:
    ScopedDispatch(TouchMoveLoopPromoter& promoter, DispatchFrame frame);

    ScopedDispatch(const ScopedDispatch&) = delete;
    ScopedDispatch& operator=(const ScopedDispatch&) = delete;

    ~ScopedDispatch();

    bool forwarded() const { return forwarded_; }
    bool ended() const { return ended_; }

   private:
    friend class TouchMoveLoopPromoter;

    TouchMoveLoopPromoter& promoter_;
    DispatchFrame frame_;
    ScopedDispatch* prev_ = nullptr;
    bool forwarded_ = false;
    bool ended_ = false;
  };

  struct PromotionResult {
    TouchMousePromotionOutcome outcome =
        TouchMousePromotionOutcome::kNotPromotedAfterFlush;
    // Screen coordinates in physical pixels of the consumed promoted press.
    std::optional<gfx::Point> promoted_pos;
  };

  TouchMoveLoopPromoter();
  TouchMoveLoopPromoter(const TouchMoveLoopPromoter&) = delete;
  TouchMoveLoopPromoter& operator=(const TouchMoveLoopPromoter&) = delete;
  ~TouchMoveLoopPromoter();

  static TouchMoveLoopPromoter& GetForCurrentThread();
  static bool ShouldProceedToMoveLoop(TouchMousePromotionOutcome outcome);

  bool IsPromoting() const;
  // Returns true when left-button promotion is still pending for a live
  // primary touch contact (i.e. `VK_LBUTTON` is not yet pressed and the
  // contact's source and pointer windows are still valid).
  bool HasPendingPromotion() const;
  std::optional<ActiveContact> GetActivePrimaryContact() const;
  bool IsActivePrimaryPointer(uint32_t pointer_id) const;

  // Records `contact` as the active primary touch contact once `WM_POINTERDOWN`
  // unwinds unhandled so `DefWindowProc()` will see it.
  void SetPrimaryContact(ActiveContact contact);

  // Clears active contact tracking and aborts any matching promotion attempt.
  void OnPointerEnded(uint32_t pointer_id);
  void OnPrimaryPointerDown();
  void OnWindowClosedOrDestroyed(HWND window);
  // Aborts any active promotion attempt when a competing native modal loop
  // (e.g. `WM_ENTERMENULOOP` or `WM_ENTERSIZEMOVE`) starts on this thread.
  void OnCompetingModalLoopEntered();
  // Aborts an active promotion attempt targeting `window` on `WM_CANCELMODE`.
  void OnCancelMode(HWND window);

  // Message hook called from `HWNDMessageHandler` while promotion may be
  // active.
  bool ShouldPreventMouseActivate(UINT mouse_msg) const;

  // Flushes any unforwarded triggering update to `DefWindowProc()` and performs
  // a strictly non-blocking `PeekMessage()` scan to consume a queued
  // touch-promoted left-button press so thread `VK_LBUTTON` state is updated
  // before `SC_MOVE`. `is_target_alive` must return false once `target_hwnd` is
  // closing or destroyed.
  PromotionResult Promote(HWND target_hwnd,
                          ActiveContact contact,
                          base::FunctionRef<bool()> is_target_alive);

  [[nodiscard]] base::ScopedClosureRunner SetDefWindowProcForTesting(
      DefWindowProcCallback callback);

 private:
  struct PromotionState;

  void PushDispatch(ScopedDispatch* dispatch);
  void PopDispatch(ScopedDispatch* dispatch);
  ScopedDispatch* FindUnforwardedUpdate(uint32_t pointer_id) const;

  std::optional<ActiveContact> primary_contact_;
  STACK_ALLOCATED_IGNORE("head pointer to stack-scoped ScopedDispatch frames")
  RAW_PTR_EXCLUSION ScopedDispatch* top_dispatch_ = nullptr;
  STACK_ALLOCATED_IGNORE("pointer to stack-scoped PromotionState in Promote()")
  RAW_PTR_EXCLUSION PromotionState* active_promotion_ = nullptr;
  DefWindowProcCallback def_window_proc_for_testing_;
  base::WeakPtrFactory<TouchMoveLoopPromoter> weak_factory_{this};
};

}  // namespace views

#endif  // UI_VIEWS_WIN_TOUCH_MOVE_LOOP_PROMOTER_H_
