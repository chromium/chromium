// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/win/touch_move_loop_promoter.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/check.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "base/threading/thread.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/win/touch_move_loop_test_util.h"

namespace views {
namespace {

using test::kTouchMessageExtraInfo;
using test::PopMsg;
using test::ScopedGetMessageHook;
using test::ScopedThreadLeftButtonDown;

constexpr uint32_t kPrimaryId = 101;
constexpr uint32_t kOtherId = 202;

// RAII wrapper for a lightweight test `HWND`.
class ScopedHwnd {
 public:
  explicit ScopedHwnd(HWND parent = nullptr)
      : hwnd_(::CreateWindowEx(
            0,
            L"STATIC",
            L"",
            parent ? (WS_CHILD | WS_VISIBLE) : WS_OVERLAPPEDWINDOW,
            100,
            120,
            200,
            160,
            parent,
            nullptr,
            nullptr,
            nullptr)) {
    CHECK(hwnd_);
  }

  ScopedHwnd(const ScopedHwnd&) = delete;
  ScopedHwnd& operator=(const ScopedHwnd&) = delete;

  ~ScopedHwnd() { Reset(); }

  HWND get() const { return hwnd_; }

  void Reset() {
    if (hwnd_ && ::IsWindow(hwnd_)) {
      ::DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
  }

 private:
  HWND hwnd_ = nullptr;
};

// RAII helper that drains unrelated queued posted messages (stopping at
// `WM_QUIT` or `WM_TIMER`) and re-posts them on destruction.
class ScopedPostedMessageStash {
 public:
  ScopedPostedMessageStash() {
    for (int i = 0; i < 64; ++i) {
      MSG msg = {};
      if (!::PeekMessage(&msg, nullptr, 0, 0,
                         PM_NOREMOVE | PM_QS_POSTMESSAGE) ||
          msg.message == WM_QUIT || msg.message == WM_TIMER) {
        break;
      }
      if (!::PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE | PM_QS_POSTMESSAGE)) {
        break;
      }
      if (msg.message == WM_QUIT) {
        ::PostQuitMessage(static_cast<int>(msg.wParam));
        break;
      }
      stashed_msgs_.push_back(msg);
    }
  }

  ScopedPostedMessageStash(const ScopedPostedMessageStash&) = delete;
  ScopedPostedMessageStash& operator=(const ScopedPostedMessageStash&) = delete;

  ~ScopedPostedMessageStash() {
    const DWORD thread_id = ::GetCurrentThreadId();
    for (const MSG& msg : stashed_msgs_) {
      if (msg.hwnd) {
        if (::IsWindow(msg.hwnd)) {
          ::PostMessage(msg.hwnd, msg.message, msg.wParam, msg.lParam);
        }
      } else {
        ::PostThreadMessage(thread_id, msg.message, msg.wParam, msg.lParam);
      }
    }
  }

 private:
  std::vector<MSG> stashed_msgs_;
};

TouchMoveLoopPromoter::DispatchFrame MakeDispatchFrame(HWND source_hwnd,
                                                       HWND dispatch_hwnd,
                                                       UINT message,
                                                       uint32_t pointer_id,
                                                       bool is_update,
                                                       WPARAM w_param = 0,
                                                       LPARAM l_param = 0) {
  TouchMoveLoopPromoter::DispatchFrame frame;
  frame.source_hwnd = source_hwnd;
  frame.dispatch_hwnd = dispatch_hwnd;
  frame.message = message;
  frame.w_param = w_param;
  frame.l_param = l_param;
  frame.pointer_id = pointer_id;
  frame.is_update = is_update;
  return frame;
}

}  // namespace

class TouchMoveLoopPromoterTest : public ::testing::Test {
 protected:
  void TearDown() override {
    constexpr std::array<UINT, 6> kCleanupMsgs = {
        WM_LBUTTONDOWN,     WM_NCLBUTTONDOWN, WM_LBUTTONDBLCLK,
        WM_NCLBUTTONDBLCLK, WM_LBUTTONUP,     WM_QUIT};
    for (UINT msg : kCleanupMsgs) {
      while (PopMsg(msg)) {
      }
    }
  }

  TouchMoveLoopPromoter promoter_;
  ScopedThreadLeftButtonDown lbutton_up_{/*down=*/false};
};

TEST_F(TouchMoveLoopPromoterTest, ShouldProceedToMoveLoopMatchesOutcomes) {
  EXPECT_TRUE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kAlreadyPromoted));
  EXPECT_TRUE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kNoActiveTouchPointer));
  EXPECT_TRUE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kSkippedFeatureDisabled));
  EXPECT_TRUE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kPromotedAfterFlush));

  EXPECT_FALSE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kNotPromotedAfterFlush));
  EXPECT_FALSE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kAbortedPointerEnded));
  EXPECT_FALSE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kAbortedCanceled));
  EXPECT_FALSE(TouchMoveLoopPromoter::ShouldProceedToMoveLoop(
      TouchMousePromotionOutcome::kAbortedWindowDestroyed));
}

TEST_F(TouchMoveLoopPromoterTest, ContactLifecycleAndThreadLocalSingleton) {
  ScopedHwnd source;
  ScopedHwnd pointer;
  EXPECT_FALSE(promoter_.IsPromoting());
  EXPECT_FALSE(promoter_.GetActivePrimaryContact().has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));

  promoter_.SetPrimaryContact({kPrimaryId, source.get(), pointer.get()});
  ASSERT_TRUE(promoter_.GetActivePrimaryContact().has_value());
  EXPECT_EQ(kPrimaryId, promoter_.GetActivePrimaryContact()->pointer_id);
  EXPECT_EQ(source.get(), promoter_.GetActivePrimaryContact()->source_hwnd);
  EXPECT_EQ(pointer.get(), promoter_.GetActivePrimaryContact()->pointer_hwnd);
  EXPECT_TRUE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kOtherId));

  // Thread-local singleton is isolated from local test instances and from
  // other threads.
  TouchMoveLoopPromoter& tls_promoter =
      TouchMoveLoopPromoter::GetForCurrentThread();
  EXPECT_EQ(&tls_promoter, &TouchMoveLoopPromoter::GetForCurrentThread());
  EXPECT_NE(&tls_promoter, &promoter_);
  EXPECT_FALSE(tls_promoter.IsActivePrimaryPointer(kPrimaryId));

  {
    base::Thread worker("PromoterTlsTest");
    ASSERT_TRUE(worker.Start());
    tls_promoter.SetPrimaryContact({kPrimaryId, source.get(), pointer.get()});
    TouchMoveLoopPromoter* worker_promoter = nullptr;
    bool worker_saw_main_contact = true;
    base::WaitableEvent done;
    worker.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          worker_promoter = &TouchMoveLoopPromoter::GetForCurrentThread();
          worker_saw_main_contact =
              worker_promoter->IsActivePrimaryPointer(kPrimaryId);
          worker_promoter->SetPrimaryContact(
              {kOtherId, source.get(), pointer.get()});
          worker_promoter->OnPointerEnded(kOtherId);
          done.Signal();
        }));
    done.Wait();
    worker.Stop();
    EXPECT_NE(&tls_promoter, worker_promoter);
    EXPECT_FALSE(worker_saw_main_contact);
    EXPECT_TRUE(tls_promoter.IsActivePrimaryPointer(kPrimaryId));
    tls_promoter.OnPointerEnded(kPrimaryId);
  }

  // Ending an unrelated pointer leaves the primary contact intact.
  promoter_.OnPointerEnded(kOtherId);
  EXPECT_TRUE(promoter_.IsActivePrimaryPointer(kPrimaryId));

  // Ending the active primary pointer clears it.
  promoter_.OnPointerEnded(kPrimaryId);
  EXPECT_FALSE(promoter_.GetActivePrimaryContact().has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));

  // A new primary pointer down clears any existing contact.
  promoter_.SetPrimaryContact({kPrimaryId, source.get(), pointer.get()});
  promoter_.OnPrimaryPointerDown();
  EXPECT_FALSE(promoter_.GetActivePrimaryContact().has_value());
}

TEST_F(TouchMoveLoopPromoterTest,
       ScopedDispatchOnPointerEndedTargetsMatchingFrame) {
  ScopedHwnd win;
  TouchMoveLoopPromoter::ScopedDispatch outer(
      promoter_,
      MakeDispatchFrame(win.get(), win.get(), WM_POINTERDOWN, kPrimaryId,
                        /*is_update=*/false));
  EXPECT_FALSE(outer.forwarded());
  EXPECT_FALSE(outer.ended());

  // `OnPointerEnded()` traverses below `top_dispatch_` to end a matching outer
  // frame without disturbing an unrelated inner frame.
  TouchMoveLoopPromoter::ScopedDispatch inner(
      promoter_,
      MakeDispatchFrame(win.get(), win.get(), WM_POINTERUPDATE, kOtherId,
                        /*is_update=*/true));
  EXPECT_FALSE(inner.forwarded());
  EXPECT_FALSE(inner.ended());

  promoter_.OnPointerEnded(kPrimaryId);
  EXPECT_TRUE(outer.ended());
  EXPECT_FALSE(inner.ended());

  promoter_.OnPointerEnded(kOtherId);
  EXPECT_TRUE(inner.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       ScopedDispatchOnPrimaryPointerDownEndsAllFrames) {
  // `OnPrimaryPointerDown()` traverses the entire active stack and marks every
  // live dispatch frame ended.
  ScopedHwnd win;
  TouchMoveLoopPromoter::ScopedDispatch outer_live(
      promoter_,
      MakeDispatchFrame(win.get(), win.get(), WM_POINTERUPDATE, kPrimaryId,
                        /*is_update=*/true));
  TouchMoveLoopPromoter::ScopedDispatch inner_live(
      promoter_,
      MakeDispatchFrame(win.get(), win.get(), WM_POINTERUPDATE, kOtherId,
                        /*is_update=*/true));
  promoter_.OnPrimaryPointerDown();
  EXPECT_TRUE(outer_live.ended());
  EXPECT_TRUE(inner_live.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       OnWindowClosedOrDestroyedIgnoresUnrelatedAndEndsOuterDispatch) {
  ScopedHwnd source;
  ScopedHwnd pointer(source.get());
  ScopedHwnd target;
  ScopedHwnd unrelated;

  const auto frame =
      MakeDispatchFrame(source.get(), pointer.get(), WM_POINTERUPDATE,
                        kPrimaryId, /*is_update=*/true);

  // Null and unrelated HWNDs are no-ops; closing `pointer_hwnd` walks below
  // an unrelated inner dispatch frame to clear the contact and end the outer
  // dispatch frame.
  promoter_.SetPrimaryContact({kPrimaryId, source.get(), pointer.get()});
  TouchMoveLoopPromoter::ScopedDispatch outer_dispatch(promoter_, frame);
  TouchMoveLoopPromoter::ScopedDispatch inner_dispatch(
      promoter_,
      MakeDispatchFrame(unrelated.get(), unrelated.get(), WM_POINTERUPDATE,
                        kOtherId, /*is_update=*/true));
  promoter_.OnWindowClosedOrDestroyed(nullptr);
  promoter_.OnWindowClosedOrDestroyed(target.get());
  EXPECT_TRUE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_FALSE(outer_dispatch.ended());
  EXPECT_FALSE(inner_dispatch.ended());

  promoter_.OnWindowClosedOrDestroyed(pointer.get());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(outer_dispatch.ended());
  EXPECT_FALSE(inner_dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       OnWindowClosedOrDestroyedPointerHwndDuringPromotionAborts) {
  // Closing `pointer_hwnd` during promotion aborts synchronously with
  // `kAbortedPointerEnded`, while closing an unrelated window does not abort.
  ScopedHwnd source;
  ScopedHwnd pointer(source.get());
  ScopedHwnd target;
  ScopedHwnd unrelated;
  const auto frame =
      MakeDispatchFrame(source.get(), pointer.get(), WM_POINTERUPDATE,
                        kPrimaryId, /*is_update=*/true);
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               pointer.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(promoter_, frame);
  bool prevents_after_unrelated = false;
  bool prevents_after_pointer = true;
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnWindowClosedOrDestroyed(unrelated.get());
        prevents_after_unrelated =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        promoter_.OnWindowClosedOrDestroyed(pointer.get());
        prevents_after_pointer =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
      }));
  const auto result =
      promoter_.Promote(target.get(), contact, []() { return true; });
  EXPECT_TRUE(prevents_after_unrelated);
  EXPECT_FALSE(prevents_after_pointer);
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       OnWindowClosedOrDestroyedSourceHwndDuringPromotionAborts) {
  // Closing `source_hwnd` (`!= dispatch_hwnd`) during promotion aborts
  // synchronously with `kAbortedPointerEnded` and ends the dispatch frame.
  ScopedHwnd source;
  ScopedHwnd pointer(source.get());
  ScopedHwnd target;
  ScopedHwnd unrelated;
  const auto frame =
      MakeDispatchFrame(source.get(), pointer.get(), WM_POINTERUPDATE,
                        kPrimaryId, /*is_update=*/true);
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               pointer.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(promoter_, frame);
  bool prevents_after_unrelated = false;
  bool prevents_after_source = true;
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnWindowClosedOrDestroyed(unrelated.get());
        prevents_after_unrelated =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        promoter_.OnWindowClosedOrDestroyed(source.get());
        prevents_after_source =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
      }));
  const auto result =
      promoter_.Promote(target.get(), contact, []() { return true; });
  EXPECT_TRUE(prevents_after_unrelated);
  EXPECT_FALSE(prevents_after_source);
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       OnWindowClosedOrDestroyedTargetHwndTakesPrecedenceOverSource) {
  // Closing `target_hwnd` takes precedence (`kAbortedWindowDestroyed`) even
  // when `target_hwnd == source_hwnd`.
  ScopedHwnd source;
  ScopedHwnd pointer(source.get());
  const auto frame =
      MakeDispatchFrame(source.get(), pointer.get(), WM_POINTERUPDATE,
                        kPrimaryId, /*is_update=*/true);
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               pointer.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(promoter_, frame);
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnWindowClosedOrDestroyed(source.get());
      }));
  const auto result =
      promoter_.Promote(source.get(), contact, []() { return true; });
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedWindowDestroyed,
            result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
}

TEST_F(TouchMoveLoopPromoterTest,
       FlushForwardsCurrentThreadUpdateAndPromotesImmediately) {
  ScopedHwnd source;
  ScopedHwnd child(source.get());

  // Same-thread `dispatch_hwnd` (`!= source_hwnd`) forwards to
  // `DefWindowProc()` and promotes immediately when `VK_LBUTTON` becomes down.
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child.get()};
  promoter_.SetPrimaryContact(contact);
  const auto frame = MakeDispatchFrame(
      source.get(), child.get(), WM_POINTERUPDATE, kPrimaryId,
      /*is_update=*/true, MAKEWPARAM(kPrimaryId, 0x1234), MAKELPARAM(25, 35));
  TouchMoveLoopPromoter::ScopedDispatch dispatch(promoter_, frame);

  int flush_calls = 0;
  HWND flushed_hwnd = nullptr;
  UINT flushed_msg = 0;
  WPARAM flushed_w = 0;
  LPARAM flushed_l = 0;
  ScopedThreadLeftButtonDown lbutton(/*down=*/false);
  auto hook = promoter_.SetDefWindowProcForTesting(base::BindLambdaForTesting(
      [&](HWND hwnd, UINT msg, WPARAM w_param, LPARAM l_param) {
        ++flush_calls;
        flushed_hwnd = hwnd;
        flushed_msg = msg;
        flushed_w = w_param;
        flushed_l = l_param;
        lbutton.Set(true);
      }));

  const auto result =
      promoter_.Promote(source.get(), contact, []() { return true; });
  EXPECT_EQ(TouchMousePromotionOutcome::kPromotedAfterFlush, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_EQ(1, flush_calls);
  EXPECT_EQ(child.get(), flushed_hwnd);
  EXPECT_EQ(static_cast<UINT>(WM_POINTERUPDATE), flushed_msg);
  EXPECT_EQ(frame.w_param, flushed_w);
  EXPECT_EQ(frame.l_param, flushed_l);
  EXPECT_TRUE(dispatch.forwarded());
}

TEST_F(TouchMoveLoopPromoterTest,
       FlushSelectsMatchingUnforwardedUpdateInNestedStackAndDoesNotReflush) {
  ScopedHwnd source;
  ScopedHwnd child(source.get());
  ScopedHwnd ended_win;

  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child.get()};
  promoter_.SetPrimaryContact(contact);

  std::vector<WPARAM> flushed_w_params;
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM w_param, LPARAM) {
        flushed_w_params.push_back(w_param);
      }));

  TouchMoveLoopPromoter::ScopedDispatch bottom_update(
      promoter_,
      MakeDispatchFrame(source.get(), child.get(), WM_POINTERUPDATE, kPrimaryId,
                        /*is_update=*/true, /*w_param=*/1));
  TouchMoveLoopPromoter::ScopedDispatch top_update(
      promoter_,
      MakeDispatchFrame(source.get(), source.get(), WM_POINTERUPDATE,
                        kPrimaryId, /*is_update=*/true, /*w_param=*/2));

  // First promotion flushes only the topmost unforwarded primary update.
  EXPECT_EQ(
      TouchMousePromotionOutcome::kNotPromotedAfterFlush,
      promoter_.Promote(source.get(), contact, []() { return true; }).outcome);
  EXPECT_TRUE(top_update.forwarded());
  EXPECT_FALSE(bottom_update.forwarded());
  ASSERT_EQ(1u, flushed_w_params.size());
  EXPECT_EQ(2u, flushed_w_params[0]);

  // Stack a non-update frame, another pointer's update, and an ended primary
  // update above the already-forwarded frame. The second promotion skips all
  // four and walks down to `bottom_update`.
  TouchMoveLoopPromoter::ScopedDispatch non_update(
      promoter_,
      MakeDispatchFrame(source.get(), source.get(), WM_POINTERDOWN, kPrimaryId,
                        /*is_update=*/false, /*w_param=*/3));
  TouchMoveLoopPromoter::ScopedDispatch other_pointer(
      promoter_,
      MakeDispatchFrame(source.get(), source.get(), WM_POINTERUPDATE, kOtherId,
                        /*is_update=*/true, /*w_param=*/4));
  TouchMoveLoopPromoter::ScopedDispatch ended_update(
      promoter_,
      MakeDispatchFrame(ended_win.get(), ended_win.get(), WM_POINTERUPDATE,
                        kPrimaryId, /*is_update=*/true, /*w_param=*/5));
  promoter_.OnWindowClosedOrDestroyed(ended_win.get());
  ASSERT_TRUE(ended_update.ended());
  ASSERT_FALSE(bottom_update.ended());

  EXPECT_EQ(
      TouchMousePromotionOutcome::kNotPromotedAfterFlush,
      promoter_.Promote(source.get(), contact, []() { return true; }).outcome);
  EXPECT_FALSE(non_update.forwarded());
  EXPECT_FALSE(other_pointer.forwarded());
  EXPECT_FALSE(ended_update.forwarded());
  EXPECT_TRUE(bottom_update.forwarded());
  ASSERT_EQ(2u, flushed_w_params.size());
  EXPECT_EQ(1u, flushed_w_params[1]);

  // A third promotion finds no unforwarded live primary updates and does not
  // re-enter `DefWindowProc()`.
  EXPECT_EQ(
      TouchMousePromotionOutcome::kNotPromotedAfterFlush,
      promoter_.Promote(source.get(), contact, []() { return true; }).outcome);
  EXPECT_EQ(2u, flushed_w_params.size());
}

TEST_F(TouchMoveLoopPromoterTest, FlushSkipsCrossThreadDispatchHwnd) {
  ScopedHwnd source;
  base::Thread other_thread("CrossThreadHwndTest");
  ASSERT_TRUE(other_thread.Start());
  HWND cross_thread_hwnd = nullptr;
  base::WaitableEvent created;
  other_thread.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        cross_thread_hwnd =
            ::CreateWindowEx(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 50,
                             50, nullptr, nullptr, nullptr, nullptr);
        created.Signal();
      }));
  created.Wait();
  ASSERT_TRUE(cross_thread_hwnd);
  ASSERT_TRUE(::IsWindow(cross_thread_hwnd));

  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               cross_thread_hwnd};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_,
      MakeDispatchFrame(source.get(), cross_thread_hwnd, WM_POINTERUPDATE,
                        kPrimaryId, /*is_update=*/true));

  int flush_calls = 0;
  auto hook = promoter_.SetDefWindowProcForTesting(base::BindLambdaForTesting(
      [&](HWND, UINT, WPARAM, LPARAM) { ++flush_calls; }));
  const auto result =
      promoter_.Promote(source.get(), contact, []() { return true; });
  EXPECT_EQ(TouchMousePromotionOutcome::kNotPromotedAfterFlush, result.outcome);
  EXPECT_EQ(0, flush_calls);
  EXPECT_FALSE(dispatch.forwarded());

  base::WaitableEvent destroyed;
  other_thread.task_runner()->PostTask(FROM_HERE,
                                       base::BindLambdaForTesting([&]() {
                                         ::DestroyWindow(cross_thread_hwnd);
                                         destroyed.Signal();
                                       }));
  destroyed.Wait();
  other_thread.Stop();
}

TEST_F(TouchMoveLoopPromoterTest,
       PromotesFromQueuedTouchPressAndConvertsCoords) {
  struct PressCase {
    UINT message;
    WPARAM w_param;
    POINT pos;
    bool is_client;
  };
  constexpr PressCase kCases[] = {
      {WM_LBUTTONDOWN, MK_LBUTTON, {40, 50}, true},
      {WM_NCLBUTTONDOWN, HTCAPTION, {140, 160}, false},
      {WM_LBUTTONDBLCLK, MK_LBUTTON, {40, 50}, true},
      {WM_NCLBUTTONDBLCLK, HTCAPTION, {-140, -160}, false},
  };

  for (const PressCase& test_case : kCases) {
    SCOPED_TRACE(base::StringPrintf("msg=0x%04x", test_case.message));
    ScopedHwnd win;
    const LPARAM press_l_param = MAKELPARAM(test_case.pos.x, test_case.pos.y);
    TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                                 win.get()};
    promoter_.SetPrimaryContact(contact);

    ASSERT_TRUE(::PostMessage(win.get(), test_case.message, test_case.w_param,
                              press_l_param));

    TouchMoveLoopPromoter::PromotionResult result;
    {
      ScopedGetMessageHook hook(test_case.message);
      result = promoter_.Promote(win.get(), contact, []() { return true; });
    }

    EXPECT_EQ(TouchMousePromotionOutcome::kPromotedAfterFlush, result.outcome);
    POINT expected_pt = test_case.pos;
    if (test_case.is_client) {
      ASSERT_TRUE(::ClientToScreen(win.get(), &expected_pt));
    }
    ASSERT_TRUE(result.promoted_pos.has_value());
    EXPECT_EQ(gfx::Point(expected_pt.x, expected_pt.y), *result.promoted_pos);
    EXPECT_FALSE(PopMsg(test_case.message, win.get()));
  }
}

TEST_F(TouchMoveLoopPromoterTest,
       PromotesFromQueuedClientTouchPressWithNullHwndFallsBackToMsgPt) {
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(::PostThreadMessage(::GetCurrentThreadId(), WM_LBUTTONDOWN,
                                  MK_LBUTTON, MAKELPARAM(40, 50)));
  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook hook(base::BindLambdaForTesting(
        [](MSG* msg, bool is_remove, ScopedThreadLeftButtonDown* lbutton) {
          if (!msg->hwnd && msg->message == WM_LBUTTONDOWN) {
            msg->pt = POINT{-310, 420};
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              lbutton->Set(true);
            }
          }
        }));
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kPromotedAfterFlush, result.outcome);
  ASSERT_TRUE(result.promoted_pos.has_value());
  EXPECT_EQ(gfx::Point(-310, 420), *result.promoted_pos);
  EXPECT_FALSE(PopMsg(WM_LBUTTONDOWN));
}

TEST_F(TouchMoveLoopPromoterTest,
       PromotesFromQueuedDoubleClickLeavesEarlierNonPressMessage) {
  ScopedHwnd win;
  const LPARAM press_l_param = MAKELPARAM(40, 50);
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(::PostMessage(win.get(), WM_LBUTTONUP, 0, press_l_param));
  ASSERT_TRUE(
      ::PostMessage(win.get(), WM_LBUTTONDBLCLK, MK_LBUTTON, press_l_param));
  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook hook(WM_LBUTTONDBLCLK);
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kPromotedAfterFlush, result.outcome);
  EXPECT_FALSE(PopMsg(WM_LBUTTONDBLCLK, win.get()));
  EXPECT_TRUE(PopMsg(WM_LBUTTONUP, win.get()));
}

TEST_F(TouchMoveLoopPromoterTest,
       LeavesPhysicalMouseClickAheadOfTouchPressUntouched) {
  constexpr LPARAM kPhysicalPos = MAKELPARAM(10, 12);
  constexpr LPARAM kTouchPos = MAKELPARAM(40, 50);
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(
      ::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON, kPhysicalPos));
  ASSERT_TRUE(::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON, kTouchPos));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook hook(base::BindLambdaForTesting(
        [hwnd = win.get()](MSG* msg, bool is_remove,
                           ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            if (msg->lParam == kPhysicalPos) {
              ::SetMessageExtraInfo(0);
            } else if (msg->lParam == kTouchPos) {
              ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            }
            if (is_remove) {
              lbutton->Set(true);
            }
          }
        }));
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }

  EXPECT_EQ(TouchMousePromotionOutcome::kNotPromotedAfterFlush, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());

  // Both messages remain in FIFO order; the physical click was neither
  // removed nor dispatched out of order.
  MSG first = {};
  MSG second = {};
  ASSERT_TRUE(PopMsg(WM_LBUTTONDOWN, win.get(), &first));
  EXPECT_EQ(kPhysicalPos, first.lParam);
  ASSERT_TRUE(PopMsg(WM_LBUTTONDOWN, win.get(), &second));
  EXPECT_EQ(kTouchPos, second.lParam);
}

TEST_F(TouchMoveLoopPromoterTest,
       LeavesEarlierPhysicalNonClientClickUntouched) {
  // Earlier-timestamp `WM_NCLBUTTONDOWN` physical click vs later
  // `WM_LBUTTONDOWN` touch press (`WM_LBUTTONDOWN` is peeked first in array
  // order, so timestamp comparison must still select `WM_NCLBUTTONDOWN`).
  constexpr LPARAM kPhysicalPos = MAKELPARAM(10, 12);
  constexpr LPARAM kTouchPos = MAKELPARAM(40, 50);
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(
      ::PostMessage(win.get(), WM_NCLBUTTONDOWN, HTCAPTION, kPhysicalPos));
  ASSERT_TRUE(::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON, kTouchPos));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook hook(base::BindLambdaForTesting(
        [hwnd = win.get()](MSG* msg, bool is_remove,
                           ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd != hwnd) {
            return;
          }
          if (msg->message == WM_NCLBUTTONDOWN) {
            msg->time = 0xFFFFFFF0u;
            ::SetMessageExtraInfo(0);
            if (is_remove) {
              lbutton->Set(true);
            }
          } else if (msg->message == WM_LBUTTONDOWN) {
            msg->time = 0x00000010u;
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              lbutton->Set(true);
            }
          }
        }));
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }

  EXPECT_EQ(TouchMousePromotionOutcome::kNotPromotedAfterFlush, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_TRUE(PopMsg(WM_NCLBUTTONDOWN, win.get()));
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.get()));
}

TEST_F(TouchMoveLoopPromoterTest,
       LeavesPhysicalNonClientClickUntouchedOnTimestampTie) {
  // Exact `MSG::time` tie between `WM_NCLBUTTONDOWN` physical click and
  // `WM_LBUTTONDOWN` touch press breaks conservatively in favor of the
  // physical click so both remain untouched in the queue.
  constexpr LPARAM kPhysicalPos = MAKELPARAM(10, 12);
  constexpr LPARAM kTouchPos = MAKELPARAM(40, 50);
  constexpr DWORD kSharedTick = 0x12345678u;
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(
      ::PostMessage(win.get(), WM_NCLBUTTONDOWN, HTCAPTION, kPhysicalPos));
  ASSERT_TRUE(::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON, kTouchPos));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook hook(base::BindLambdaForTesting(
        [hwnd = win.get()](MSG* msg, bool is_remove,
                           ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd != hwnd) {
            return;
          }
          if (msg->message == WM_NCLBUTTONDOWN) {
            msg->time = kSharedTick;
            ::SetMessageExtraInfo(0);
            if (is_remove) {
              lbutton->Set(true);
            }
          } else if (msg->message == WM_LBUTTONDOWN) {
            msg->time = kSharedTick;
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              lbutton->Set(true);
            }
          }
        }));
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }

  EXPECT_EQ(TouchMousePromotionOutcome::kNotPromotedAfterFlush, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_TRUE(PopMsg(WM_NCLBUTTONDOWN, win.get()));
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.get()));
}

TEST_F(TouchMoveLoopPromoterTest,
       TouchPressWithoutLeftButtonDownStopsScanning) {
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(
      ::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10)));
  ASSERT_TRUE(::PostMessage(win.get(), WM_NCLBUTTONDOWN, HTCAPTION,
                            MAKELPARAM(20, 20)));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook hook(base::BindLambdaForTesting(
        [hwnd = win.get()](MSG* msg, bool is_remove,
                           ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd != hwnd) {
            return;
          }
          if (msg->message == WM_LBUTTONDOWN) {
            msg->time = 1000;
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            // Leave `VK_LBUTTON` up even on `PM_REMOVE`.
          } else if (msg->message == WM_NCLBUTTONDOWN) {
            msg->time = 1010;
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              lbutton->Set(true);
            }
          }
        }));
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }

  EXPECT_EQ(TouchMousePromotionOutcome::kNotPromotedAfterFlush, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  // `WM_LBUTTONDOWN` was consumed, and scanning stopped without popping
  // `WM_NCLBUTTONDOWN`.
  EXPECT_FALSE(PopMsg(WM_LBUTTONDOWN, win.get()));
  EXPECT_TRUE(PopMsg(WM_NCLBUTTONDOWN, win.get()));
}

TEST_F(TouchMoveLoopPromoterTest, AbortsOnQuitWithoutDroppingQuitMessage) {
  constexpr int kExitCode = 9;
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_,
      MakeDispatchFrame(win.get(), win.get(), WM_POINTERUPDATE, kPrimaryId,
                        /*is_update=*/true));

  std::optional<ScopedPostedMessageStash> message_stash;
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        message_stash.emplace();
        ::PostQuitMessage(kExitCode);
      }));

  const auto result =
      promoter_.Promote(win.get(), contact, []() { return true; });
  MSG quit_msg = {};
  const bool got_quit = PopMsg(WM_QUIT, nullptr, &quit_msg);

  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedCanceled, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_TRUE(got_quit);
  EXPECT_EQ(static_cast<WPARAM>(kExitCode), quit_msg.wParam);
}

TEST_F(TouchMoveLoopPromoterTest,
       EndingPrimaryPointerDuringPromotionLatchesFirstAbort) {
  // Ending an unrelated pointer keeps promotion active; ending the primary
  // pointer disarms `ShouldPreventMouseActivate()`, latches
  // `kAbortedPointerEnded` against subsequent aborts, and skips `PM_REMOVE`.
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  const auto frame = MakeDispatchFrame(win.get(), win.get(), WM_POINTERUPDATE,
                                       kPrimaryId, /*is_update=*/true);
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(promoter_, frame);
  bool prevents_after_other = false;
  bool prevents_after_primary = true;
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnPointerEnded(kOtherId);
        prevents_after_other =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        promoter_.OnPointerEnded(kPrimaryId);
        prevents_after_primary =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        promoter_.OnCompetingModalLoopEntered();
        ASSERT_TRUE(::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                                  MAKELPARAM(15, 25)));
      }));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(WM_LBUTTONDOWN);
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }
  EXPECT_TRUE(prevents_after_other);
  EXPECT_FALSE(prevents_after_primary);
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_TRUE(dispatch.ended());
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.get()));
}

TEST_F(TouchMoveLoopPromoterTest, NewPrimaryPointerDownDuringPromotionAborts) {
  // A new primary pointer down during promotion aborts with
  // `kAbortedPointerEnded`, clears the contact, and leaves queued presses.
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  const auto frame = MakeDispatchFrame(win.get(), win.get(), WM_POINTERUPDATE,
                                       kPrimaryId, /*is_update=*/true);
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(promoter_, frame);
  bool prevents_after_down = true;
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnPrimaryPointerDown();
        prevents_after_down =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        ASSERT_TRUE(::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                                  MAKELPARAM(15, 25)));
      }));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(WM_LBUTTONDOWN);
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }
  EXPECT_FALSE(prevents_after_down);
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.get()));
}

TEST_F(TouchMoveLoopPromoterTest,
       CompetingModalLoopAndShouldPreventMouseActivate) {
  ScopedHwnd win;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, win.get(),
                                               win.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_,
      MakeDispatchFrame(win.get(), win.get(), WM_POINTERUPDATE, kPrimaryId,
                        /*is_update=*/true));

  bool promoting_in_flush = false;
  bool prevents_left = false;
  bool prevents_nc_left = false;
  bool prevents_dblclk = false;
  bool prevents_nc_dblclk = false;
  bool prevents_right = true;
  bool prevents_after_cancel = true;

  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoting_in_flush = promoter_.IsPromoting();
        prevents_left = promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        prevents_nc_left =
            promoter_.ShouldPreventMouseActivate(WM_NCLBUTTONDOWN);
        prevents_dblclk =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDBLCLK);
        prevents_nc_dblclk =
            promoter_.ShouldPreventMouseActivate(WM_NCLBUTTONDBLCLK);
        prevents_right = promoter_.ShouldPreventMouseActivate(WM_RBUTTONDOWN);

        promoter_.OnCompetingModalLoopEntered();
        prevents_after_cancel =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        ASSERT_TRUE(::PostMessage(win.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                                  MAKELPARAM(15, 25)));
      }));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(WM_LBUTTONDOWN);
    result = promoter_.Promote(win.get(), contact, []() { return true; });
  }

  EXPECT_TRUE(promoting_in_flush);
  EXPECT_TRUE(prevents_left);
  EXPECT_TRUE(prevents_nc_left);
  EXPECT_TRUE(prevents_dblclk);
  EXPECT_TRUE(prevents_nc_dblclk);
  EXPECT_FALSE(prevents_right);
  EXPECT_FALSE(prevents_after_cancel);
  EXPECT_FALSE(promoter_.IsPromoting());
  EXPECT_FALSE(promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN));
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedCanceled, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, win.get()));
}

TEST_F(TouchMoveLoopPromoterTest, AbortsWhenTargetDestroyedDuringFlush) {
  // Target (`!= source_hwnd`) dies during flush alongside its child
  // `pointer_hwnd` -> exits before `PeekMessage()`, clears the dead contact,
  // and ends the dispatch frame.
  ScopedHwnd source;
  ScopedHwnd target;
  ScopedHwnd child(target.get());
  const HWND child_hwnd = child.get();
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child_hwnd};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), child_hwnd, WM_POINTERUPDATE,
                                   kPrimaryId, /*is_update=*/true));
  ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                            MAKELPARAM(10, 10)));

  bool target_alive = true;
  int peek_calls = 0;
  auto flush_hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        target_alive = false;
        target.Reset();
      }));
  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get(), &peek_calls](MSG* msg, bool,
                                           ScopedThreadLeftButtonDown*) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ++peek_calls;
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
          }
        }));
    result = promoter_.Promote(target.get(), contact,
                               [&]() { return target_alive; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedWindowDestroyed,
            result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_EQ(0, peek_calls);
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, source.get()));
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest, AbortsWhenTargetDestroyedDuringPeekNoRemove) {
  // Target (`!= source_hwnd`) dies during `PM_NOREMOVE` alongside its child
  // `pointer_hwnd` -> exits before `PM_REMOVE`, clears the dead contact, and
  // ends the dispatch frame.
  ScopedHwnd source;
  ScopedHwnd target;
  ScopedHwnd child(target.get());
  const HWND child_hwnd = child.get();
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child_hwnd};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), child_hwnd, WM_POINTERDOWN,
                                   kPrimaryId, /*is_update=*/false));
  ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                            MAKELPARAM(10, 10)));

  bool target_alive = true;
  int remove_calls = 0;
  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get(), &target, &target_alive, &remove_calls](
            MSG* msg, bool is_remove, ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (!is_remove) {
              target_alive = false;
              target.Reset();
            } else {
              ++remove_calls;
              lbutton->Set(true);
            }
          }
        }));
    result = promoter_.Promote(target.get(), contact,
                               [&]() { return target_alive; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedWindowDestroyed,
            result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_EQ(0, remove_calls);
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, source.get()));
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest, AbortsWhenTargetDestroyedDuringPeekRemove) {
  // Target (`!= source_hwnd`) dies during `PM_REMOVE` (without
  // `OnWindowClosedOrDestroyed()`) alongside its child `pointer_hwnd` even
  // while `VK_LBUTTON` becomes down -> aborts with `kAbortedWindowDestroyed`,
  // clears the dead contact, and ends the dispatch frame.
  ScopedHwnd source;
  ScopedHwnd target;
  ScopedHwnd child(target.get());
  const HWND child_hwnd = child.get();
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child_hwnd};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), child_hwnd, WM_POINTERDOWN,
                                   kPrimaryId, /*is_update=*/false));
  ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                            MAKELPARAM(10, 10)));

  bool target_alive = true;
  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get(), &target, &target_alive](
            MSG* msg, bool is_remove, ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              lbutton->Set(true);
              target_alive = false;
              target.Reset();
            }
          }
        }));
    result = promoter_.Promote(target.get(), contact,
                               [&]() { return target_alive; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedWindowDestroyed,
            result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest, AbortsWhenPointerHwndDestroyedDuringFlush) {
  // `pointer_hwnd` destroyed externally during flush while `VK_LBUTTON` stays
  // up -> aborts with `kAbortedPointerEnded` before entering `PeekMessage()`,
  // clears the contact, and ends the dispatch frame.
  ScopedHwnd source;
  ScopedHwnd child(source.get());
  const HWND child_hwnd = child.get();
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child_hwnd};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), child_hwnd, WM_POINTERUPDATE,
                                   kPrimaryId, /*is_update=*/true));
  ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                            MAKELPARAM(20, 30)));

  int peek_calls = 0;
  auto hook = promoter_.SetDefWindowProcForTesting(base::BindLambdaForTesting(
      [&](HWND, UINT, WPARAM, LPARAM) { child.Reset(); }));
  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get(), &peek_calls](MSG* msg, bool,
                                           ScopedThreadLeftButtonDown*) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ++peek_calls;
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
          }
        }));
    result = promoter_.Promote(source.get(), contact, []() { return true; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_EQ(0, peek_calls);
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, source.get()));
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       AbortsWhenPointerHwndDestroyedDuringPeekNoRemove) {
  // `pointer_hwnd` destroyed externally during `PM_NOREMOVE` -> aborts with
  // `kAbortedPointerEnded` before `PM_REMOVE`, leaves the queued press in the
  // queue, clears the contact, and ends the dispatch frame.
  ScopedHwnd source;
  ScopedHwnd child(source.get());
  const HWND child_hwnd = child.get();
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child_hwnd};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), child_hwnd, WM_POINTERDOWN,
                                   kPrimaryId, /*is_update=*/false));
  ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                            MAKELPARAM(20, 30)));

  int remove_calls = 0;
  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get(), &child, &remove_calls](
            MSG* msg, bool is_remove, ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (!is_remove) {
              child.Reset();
            } else {
              ++remove_calls;
              lbutton->Set(true);
            }
          }
        }));
    result = promoter_.Promote(source.get(), contact, []() { return true; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_EQ(0, remove_calls);
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, source.get()));
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       AbortsWhenPointerHwndDestroyedDuringPeekRemoveButtonUp) {
  // `pointer_hwnd` destroyed externally during `PM_REMOVE` while `VK_LBUTTON`
  // remains up -> aborts with `kAbortedPointerEnded` instead of
  // `kNotPromotedAfterFlush` and clears the contact.
  ScopedHwnd source;
  ScopedHwnd child(source.get());
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                            MAKELPARAM(20, 30)));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get(), &child](MSG* msg, bool is_remove,
                                      ScopedThreadLeftButtonDown*) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              child.Reset();
            }
          }
        }));
    result = promoter_.Promote(source.get(), contact, []() { return true; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
}

TEST_F(TouchMoveLoopPromoterTest,
       AbortsWhenPointerHwndDestroyedDuringPeekRemoveButtonDown) {
  // `pointer_hwnd` destroyed externally during `PM_REMOVE` after `VK_LBUTTON`
  // becomes down -> aborts with `kAbortedPointerEnded` and clears contact.
  ScopedHwnd source;
  ScopedHwnd child(source.get());
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child.get()};
  promoter_.SetPrimaryContact(contact);
  ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON,
                            MAKELPARAM(20, 30)));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get(), &child](MSG* msg, bool is_remove,
                                      ScopedThreadLeftButtonDown* lbutton) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
            if (is_remove) {
              lbutton->Set(true);
              child.Reset();
            }
          }
        }));
    result = promoter_.Promote(source.get(), contact, []() { return true; });
  }
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
}

TEST_F(TouchMoveLoopPromoterTest,
       ClearsContactWhenPointerHwndDestroyedAfterAbortLatched) {
  // `pointer_hwnd` destroyed externally while another abort
  // (`kAbortedCanceled`) is already latched still clears the dead primary
  // contact on exit.
  ScopedHwnd source;
  ScopedHwnd child(source.get());
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               child.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), child.get(), WM_POINTERUPDATE,
                                   kPrimaryId, /*is_update=*/true));

  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnCompetingModalLoopEntered();
        child.Reset();
      }));
  const auto result =
      promoter_.Promote(source.get(), contact, []() { return true; });
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedCanceled, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
}

TEST_F(TouchMoveLoopPromoterTest,
       HasPendingPromotionReflectsContactAndButtonState) {
  EXPECT_FALSE(promoter_.HasPendingPromotion());

  ScopedHwnd source;
  ScopedHwnd pointer;
  promoter_.SetPrimaryContact({kPrimaryId, source.get(), pointer.get()});
  EXPECT_TRUE(promoter_.HasPendingPromotion());

  {
    ScopedThreadLeftButtonDown lbutton(/*down=*/true);
    EXPECT_FALSE(promoter_.HasPendingPromotion());
  }
  EXPECT_TRUE(promoter_.HasPendingPromotion());

  // Destroying `pointer_hwnd` invalidates pending promotion.
  pointer.Reset();
  EXPECT_FALSE(promoter_.HasPendingPromotion());

  // Destroying `source_hwnd` while `pointer_hwnd` remains live also
  // invalidates pending promotion.
  ScopedHwnd live_pointer;
  promoter_.SetPrimaryContact({kPrimaryId, source.get(), live_pointer.get()});
  EXPECT_TRUE(promoter_.HasPendingPromotion());
  source.Reset();
  EXPECT_FALSE(promoter_.HasPendingPromotion());
}

TEST_F(TouchMoveLoopPromoterTest,
       AbortsWhenSourceHwndDestroyedDuringFlushWithLivePointer) {
  // `source_hwnd` destroyed externally during flush while an independent
  // `pointer_hwnd` stays live -> aborts with `kAbortedPointerEnded` and clears
  // the contact.
  ScopedHwnd target;
  ScopedHwnd source;
  ScopedHwnd pointer;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               pointer.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), pointer.get(),
                                   WM_POINTERUPDATE, kPrimaryId,
                                   /*is_update=*/true));

  auto hook = promoter_.SetDefWindowProcForTesting(base::BindLambdaForTesting(
      [&](HWND, UINT, WPARAM, LPARAM) { source.Reset(); }));
  const auto result =
      promoter_.Promote(target.get(), contact, []() { return true; });
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedPointerEnded, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       AbortsWhenSourceAndTargetHwndDestroyedDuringFlush) {
  // `source_hwnd` destroyed externally alongside `target_hwnd` while
  // `pointer_hwnd` stays live -> returns `kAbortedWindowDestroyed` and clears
  // the contact.
  ScopedHwnd source;
  ScopedHwnd pointer;
  bool target_alive = true;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               pointer.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), pointer.get(),
                                   WM_POINTERUPDATE, kPrimaryId,
                                   /*is_update=*/true));

  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        target_alive = false;
        source.Reset();
      }));
  const auto result = promoter_.Promote(
      source.get(), contact, [&target_alive]() { return target_alive; });
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedWindowDestroyed,
            result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest,
       ClearsContactWhenSourceHwndDestroyedAfterAbortLatched) {
  // `source_hwnd` destroyed externally while another abort (`kAbortedCanceled`)
  // is already latched still clears the dead primary contact on exit.
  ScopedHwnd target;
  ScopedHwnd source;
  ScopedHwnd pointer;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               pointer.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), pointer.get(),
                                   WM_POINTERUPDATE, kPrimaryId,
                                   /*is_update=*/true));

  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnCompetingModalLoopEntered();
        source.Reset();
      }));
  const auto result =
      promoter_.Promote(target.get(), contact, []() { return true; });
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedCanceled, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_FALSE(promoter_.IsActivePrimaryPointer(kPrimaryId));
  EXPECT_TRUE(dispatch.ended());
}

TEST_F(TouchMoveLoopPromoterTest, PopMsgDefaultInitializesOutOnFailure) {
  ScopedHwnd win;
  MSG out = {};
  out.hwnd = win.get();
  out.message = WM_USER;
  out.wParam = 1;
  out.lParam = 2;
  EXPECT_FALSE(PopMsg(WM_LBUTTONDOWN, win.get(), &out));
  EXPECT_EQ(nullptr, out.hwnd);
  EXPECT_EQ(0u, out.message);
  EXPECT_EQ(0u, out.wParam);
  EXPECT_EQ(0, out.lParam);

  // Drain unrelated posted messages so `PeekMessage()` surfaces `WM_QUIT` on
  // the `WM_LBUTTONDOWN`-filtered lookup, then restore them on scope exit.
  ScopedPostedMessageStash message_stash;

  ::PostQuitMessage(42);
  out.hwnd = win.get();
  out.message = WM_USER;
  out.wParam = 3;
  out.lParam = 4;
  const bool popped_lbutton = PopMsg(WM_LBUTTONDOWN, nullptr, &out);

  MSG quit_msg = {};
  const bool popped_quit = PopMsg(WM_QUIT, nullptr, &quit_msg);

  EXPECT_FALSE(popped_lbutton);
  EXPECT_EQ(nullptr, out.hwnd);
  EXPECT_EQ(0u, out.message);
  EXPECT_EQ(0u, out.wParam);
  EXPECT_EQ(0, out.lParam);
  EXPECT_TRUE(popped_quit);
  EXPECT_EQ(42u, quit_msg.wParam);
}

TEST_F(TouchMoveLoopPromoterTest,
       OnCancelModeAbortsMatchingTargetAndIgnoresOtherWindow) {
  ScopedHwnd source;
  ScopedHwnd target;
  ScopedHwnd other;
  TouchMoveLoopPromoter::ActiveContact contact{kPrimaryId, source.get(),
                                               source.get()};
  promoter_.SetPrimaryContact(contact);
  TouchMoveLoopPromoter::ScopedDispatch dispatch(
      promoter_, MakeDispatchFrame(source.get(), source.get(), WM_POINTERUPDATE,
                                   kPrimaryId, /*is_update=*/true));

  bool prevents_after_other = false;
  bool prevents_after_target = true;
  auto hook = promoter_.SetDefWindowProcForTesting(
      base::BindLambdaForTesting([&](HWND, UINT, WPARAM, LPARAM) {
        promoter_.OnCancelMode(other.get());
        prevents_after_other =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        promoter_.OnCancelMode(target.get());
        prevents_after_target =
            promoter_.ShouldPreventMouseActivate(WM_LBUTTONDOWN);
        ASSERT_TRUE(::PostMessage(source.get(), WM_LBUTTONDOWN, MK_LBUTTON, 0));
      }));

  TouchMoveLoopPromoter::PromotionResult result;
  {
    ScopedGetMessageHook msg_hook(base::BindLambdaForTesting(
        [hwnd = source.get()](MSG* msg, bool, ScopedThreadLeftButtonDown*) {
          if (msg->hwnd == hwnd && msg->message == WM_LBUTTONDOWN) {
            ::SetMessageExtraInfo(kTouchMessageExtraInfo);
          }
        }));
    result = promoter_.Promote(target.get(), contact, []() { return true; });
  }
  EXPECT_TRUE(prevents_after_other);
  EXPECT_FALSE(prevents_after_target);
  EXPECT_EQ(TouchMousePromotionOutcome::kAbortedCanceled, result.outcome);
  EXPECT_FALSE(result.promoted_pos.has_value());
  EXPECT_TRUE(PopMsg(WM_LBUTTONDOWN, source.get()));
}

}  // namespace views
