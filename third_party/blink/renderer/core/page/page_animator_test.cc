// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/page/page_animator.h"

#include <utility>

#include "base/functional/callback.h"
#include "base/notreached.h"
#include "base/test/bind.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/animation/animation_clock.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/frame_request_callback_collection.h"
#include "third_party/blink/renderer/core/dom/scripted_animation_controller.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

// `NativeEventListener` invoking a `base::RepeatingClosure`.
class EventCallback final : public NativeEventListener {
 public:
  explicit EventCallback(base::RepeatingClosure cb) : cb_(std::move(cb)) {}
  void Invoke(ExecutionContext*, Event*) override { cb_.Run(); }

 private:
  // Callback executed when the event fires.
  base::RepeatingClosure cb_;
};

// `FrameCallback` invoking a `base::RepeatingClosure`.
class RafCallback final : public FrameCallback {
 public:
  explicit RafCallback(base::RepeatingClosure cb) : cb_(std::move(cb)) {}
  void Invoke(double) override { cb_.Run(); }

 private:
  // Callback executed when the frame callback runs.
  base::RepeatingClosure cb_;
};

}  // namespace

class PageAnimatorTest : public RenderingTest {
 public:
  // Rendering step targeted when scheduling test callbacks.
  enum class Step { kResize, kTask, kRaf };

  PageAnimatorTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}

  PageAnimator& Animator() { return GetPage().Animator(); }
  Document& Doc() { return GetDocument(); }
  const Vector<int>& Order() const { return order_; }
  void Record(int id) { order_.push_back(id); }
  bool IsAnimationScheduled() const {
    return GetChromeClient().AnimationScheduled();
  }
  void ClearScheduled() { GetChromeClient().UnsetAnimationScheduled(); }

  // Advances `frame_time_` by 16ms and returns the new frame timestamp.
  base::TimeTicks NextFrameTime() {
    return frame_time_ += base::Milliseconds(16);
  }
  void ServiceFrame() { Animator().ServiceScriptedAnimations(NextFrameTime()); }

  // Initializes a same-page child iframe for multi-document tests.
  void InitChildFrame() {
    SetBodyInnerHTML("<iframe id='child'></iframe>");
    SetChildFrameHTML("<div>child</div>");
    UpdateAllLifecyclePhasesForTest();
  }

  // Overrides `AnimationClock`s via `tick_clock_` and returns its start time.
  base::TimeTicks InitDynamicClock() {
    tick_clock_.SetNowTicks(base::TimeTicks::Now());
    Animator().Clock().OverrideDynamicClockForTesting(&tick_clock_);
    Doc().GetAnimationClock().OverrideDynamicClockForTesting(&tick_clock_);
    return tick_clock_.NowTicks();
  }

  // Advances `tick_clock_` by `delta` and marks a new task boundary.
  void AdvanceClock(base::TimeDelta delta) {
    tick_clock_.Advance(delta);
    AnimationClock::NotifyTaskStart();
  }

  // Schedules `fn` on `doc` during `step`.
  template <typename Fn>
  void Schedule(Document& doc, Step step, Fn fn) {
    auto cb = base::BindLambdaForTesting(std::move(fn));
    auto& controller = doc.GetScriptedAnimationController();
    switch (step) {
      case Step::kResize: {
        doc.addEventListener(
            event_type_names::kResize,
            MakeGarbageCollected<EventCallback>(std::move(cb)));
        auto* event = Event::Create(event_type_names::kResize);
        event->SetTarget(&doc);
        controller.EnqueueEvent(event);
        return;
      }
      case Step::kTask:
        controller.EnqueueTask(std::move(cb));
        return;
      case Step::kRaf:
        controller.RegisterFrameCallback(
            MakeGarbageCollected<RafCallback>(std::move(cb)),
            FrameCallbackType::kWebExposed);
        return;
    }
    NOTREACHED();
  }
  // Schedules a callback that appends `id` to `order_` on `doc` during `step`.
  void Schedule(Document& doc, Step step, int id) {
    Schedule(doc, step, [this, id] { Record(id); });
  }

 protected:
  void TearDown() override {
    const auto* default_tick_clock = base::DefaultTickClock::GetInstance();
    Animator().Clock().OverrideDynamicClockForTesting(default_tick_clock);
    Doc().GetAnimationClock().OverrideDynamicClockForTesting(
        default_tick_clock);
    RenderingTest::TearDown();
  }

 private:
  // Recorded callback IDs for ordering assertions.
  Vector<int> order_;
  // Test clock passed to `AnimationClock`s; `TearDown()` restores both clocks
  // to `base::DefaultTickClock` before `Page` teardown.
  base::SimpleTestTickClock tick_clock_;
  // Monotonically increasing frame timestamp used across frames.
  base::TimeTicks frame_time_ = base::TimeTicks::Now();
};

// Re-entering `ServiceScriptedAnimations()` defers all steps and keeps clock.
TEST_F(PageAnimatorTest, ReentrantServiceScriptedAnimationsDefersAllSteps) {
  const base::TimeTicks outer_time = NextFrameTime();
  Schedule(Doc(), Step::kTask, [&] {
    Record(/*id=*/1);
    Schedule(Doc(), Step::kResize, /*id=*/10);
    Schedule(Doc(), Step::kTask, /*id=*/11);
    ServiceFrame();
    EXPECT_TRUE(Animator().IsServicingAnimations());
    EXPECT_EQ(Animator().Clock().CurrentTime(), outer_time);
  });
  Schedule(Doc(), Step::kRaf, /*id=*/2);

  Animator().ServiceScriptedAnimations(outer_time);
  EXPECT_THAT(Order(), testing::ElementsAre(1, 2));
  ServiceFrame();
  EXPECT_THAT(Order(), testing::ElementsAre(1, 2, 10, 11));
}

// A deferred re-entrant call reschedules once on outer exit without looping.
TEST_F(PageAnimatorTest, ReentrantServiceScriptedAnimationsReschedulesWork) {
  InitChildFrame();
  Schedule(ChildDocument(), Step::kRaf, [&] {
    Schedule(Doc(), Step::kTask, /*id=*/1);
    ClearScheduled();
    ServiceFrame();
    EXPECT_FALSE(IsAnimationScheduled());
  });

  ServiceFrame();
  EXPECT_TRUE(IsAnimationScheduled());
  EXPECT_TRUE(Order().empty());

  ClearScheduled();
  ServiceFrame();
  EXPECT_THAT(Order(), testing::ElementsAre(1));
  EXPECT_FALSE(IsAnimationScheduled());
}

// Nested `PostAnimate()` calls during servicing must keep the clock locked.
TEST_F(PageAnimatorTest, PostAnimateIgnoredWhileServicingAnimations) {
  const base::TimeTicks frame_time = InitDynamicClock();
  base::TimeTicks doc_time;
  Schedule(Doc(), Step::kTask, [&] {
    Record(/*id=*/1);
    doc_time = Doc().GetAnimationClock().CurrentTime();
    Animator().PostAnimate();
    AdvanceClock(base::Seconds(5));
    EXPECT_EQ(Animator().Clock().CurrentTime(), frame_time);
    EXPECT_EQ(Doc().GetAnimationClock().CurrentTime(), doc_time);
  });

  Animator().ServiceScriptedAnimations(frame_time);
  EXPECT_THAT(Order(), testing::ElementsAre(1));

  Animator().PostAnimate();
  AdvanceClock(base::Seconds(5));
  EXPECT_GT(Animator().Clock().CurrentTime(), frame_time);
  EXPECT_GT(Doc().GetAnimationClock().CurrentTime(), doc_time);
}

}  // namespace blink
