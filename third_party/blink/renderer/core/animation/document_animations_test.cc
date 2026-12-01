// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/document_animations.h"

#include "cc/animation/animation_timeline.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_timeline_trigger_options.h"
#include "third_party/blink/renderer/core/animation/animation_timeline.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/scroll_timeline.h"
#include "third_party/blink/renderer/core/animation/timeline_trigger.h"
#include "third_party/blink/renderer/core/animation/timeline_trigger_range_list.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"

using ::testing::_;
using ::testing::Mock;
using ::testing::Return;

namespace blink {

class MockAnimationTimeline : public AnimationTimeline {
 public:
  MockAnimationTimeline(Document* document) : AnimationTimeline(document) {}

  MOCK_CONST_METHOD0(IsActive, bool());
  MOCK_METHOD0(ZeroTime, AnimationTimeDelta());
  MOCK_METHOD0(InitialStartTimeForAnimations, std::optional<base::TimeDelta>());
  MOCK_METHOD0(NeedsAnimationTimingUpdate, bool());
  MOCK_CONST_METHOD0(HasOutdatedAnimation, bool());
  MOCK_CONST_METHOD0(HasAnimations, bool());
  MOCK_METHOD1(ServiceAnimations, void(TimingUpdateReason));
  MOCK_CONST_METHOD0(AnimationsNeedingUpdateCount, wtf_size_t());
  MOCK_METHOD0(ScheduleNextService, void());
  MOCK_METHOD0(EnsureCompositorTimeline, cc::AnimationTimeline*());

  void Trace(Visitor* visitor) const override {
    AnimationTimeline::Trace(visitor);
  }

 protected:
  MOCK_METHOD0(CurrentTimeInternal, std::optional<base::TimeDelta>());
};

// A trigger on a scroll timeline, so that it can use a compositor trigger.
class MockTimelineTrigger : public TimelineTrigger {
 public:
  explicit MockTimelineTrigger(Document& document)
      : TimelineTrigger(CreateScrollTimelineRanges(document)) {}

  MOCK_METHOD(void, CreateCompositorTrigger, (), (override));
  MOCK_METHOD(void, ExecutePendingCompositorNotifications, (), (override));

 private:
  static TimelineTriggerRangeList* CreateScrollTimelineRanges(
      Document& document) {
    TimelineTriggerOptions* options = TimelineTriggerOptions::Create();
    options->setTimeline(
        ScrollTimeline::Create(&document, document.ScrollingElementNoLayout(),
                               ScrollTimeline::ScrollAxis::kBlock));
    HeapVector<Member<TimelineTriggerOptions>> options_list;
    options_list.push_back(options);
    return TimelineTriggerRangeList::Create(document.GetExecutionContext(),
                                            options_list, ASSERT_NO_EXCEPTION);
  }
};

class DocumentAnimationsTest : public RenderingTest {
 protected:
  DocumentAnimationsTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}

  void SetUp() override {
    EnableCompositing();
    RenderingTest::SetUp();
    helper_.Initialize(nullptr, nullptr, nullptr);
    document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
    UpdateAllLifecyclePhasesForTest();
  }

  void TearDown() override {
    document.Release();
    ThreadState::Current()->CollectAllGarbageForTesting();
  }

  void UpdateAllLifecyclePhasesForTest() {
    document->View()->UpdateAllLifecyclePhasesForTest();
  }

  Persistent<Document> document;

 private:
  frame_test_helpers::WebViewHelper helper_;
};

// Test correctness of DocumentAnimations::NeedsAnimationTimingUpdate.
TEST_F(DocumentAnimationsTest, NeedsAnimationTimingUpdate) {
  // 1. Test that if all timelines don't require timing update,
  // DocumentAnimations::NeedsAnimationTimingUpdate returns false.
  MockAnimationTimeline* timeline1 =
      MakeGarbageCollected<MockAnimationTimeline>(document);
  MockAnimationTimeline* timeline2 =
      MakeGarbageCollected<MockAnimationTimeline>(document);

  EXPECT_CALL(*timeline1, HasOutdatedAnimation()).WillOnce(Return(false));
  EXPECT_CALL(*timeline1, NeedsAnimationTimingUpdate()).WillOnce(Return(false));
  EXPECT_CALL(*timeline2, HasOutdatedAnimation()).WillOnce(Return(false));
  EXPECT_CALL(*timeline2, NeedsAnimationTimingUpdate()).WillOnce(Return(false));

  EXPECT_FALSE(document->GetDocumentAnimations().NeedsAnimationTimingUpdate());

  Mock::VerifyAndClearExpectations(timeline1);
  Mock::VerifyAndClearExpectations(timeline2);

  // 2. Test that if at least one timeline requires timing update,
  // DocumentAnimations::NeedsAnimationTimingUpdate returns true.
  EXPECT_CALL(*timeline2, HasOutdatedAnimation()).WillRepeatedly(Return(false));
  EXPECT_CALL(*timeline2, NeedsAnimationTimingUpdate())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(*timeline1, HasOutdatedAnimation()).WillRepeatedly(Return(true));
  EXPECT_CALL(*timeline1, NeedsAnimationTimingUpdate())
      .WillRepeatedly(Return(false));

  EXPECT_TRUE(document->GetDocumentAnimations().NeedsAnimationTimingUpdate());
}

// Test correctness of
// DocumentAnimations::UpdateAnimationTimingForAnimationFrame.
TEST_F(DocumentAnimationsTest, UpdateAnimationTimingServicesAllTimelines) {
  // Test that all timelines are traversed to perform timing update.
  MockAnimationTimeline* timeline1 =
      MakeGarbageCollected<MockAnimationTimeline>(document);
  MockAnimationTimeline* timeline2 =
      MakeGarbageCollected<MockAnimationTimeline>(document);

  EXPECT_CALL(*timeline1, ServiceAnimations(_));
  EXPECT_CALL(*timeline2, ServiceAnimations(_));

  document->GetDocumentAnimations().UpdateAnimationTimingForAnimationFrame();
}

// Regression test for crbug.com/567611698: adding new timelines while servicing
// animations must not invalidate iteration over the document's timelines set.
TEST_F(DocumentAnimationsTest,
       UpdateAnimationTimingAllowsTimelineAdditionDuringService) {
  MockAnimationTimeline* timeline1 =
      MakeGarbageCollected<MockAnimationTimeline>(document);
  MockAnimationTimeline* timeline2 =
      MakeGarbageCollected<MockAnimationTimeline>(document);

  HeapVector<Member<MockAnimationTimeline>> added_timelines;
  EXPECT_CALL(*timeline1, ServiceAnimations(_))
      .WillOnce([&](TimingUpdateReason) {
        for (int i = 0; i < 64; ++i) {
          auto* added = MakeGarbageCollected<MockAnimationTimeline>(document);
          EXPECT_CALL(*added, ServiceAnimations(_)).Times(0);
          added_timelines.push_back(added);
        }
      });
  EXPECT_CALL(*timeline2, ServiceAnimations(_));

  document->GetDocumentAnimations().UpdateAnimationTimingForAnimationFrame();
  EXPECT_GE(document->GetDocumentAnimations().GetTimelinesForTesting().size(),
            66u);
}

// Test correctness of DocumentAnimations::UpdateAnimations.
TEST_F(DocumentAnimationsTest, UpdateAnimationsUpdatesAllTimelines) {
  // Test that all timelines are traversed to schedule next service.
  MockAnimationTimeline* timeline1 =
      MakeGarbageCollected<MockAnimationTimeline>(document);
  MockAnimationTimeline* timeline2 =
      MakeGarbageCollected<MockAnimationTimeline>(document);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_CALL(*timeline1, HasAnimations()).WillOnce(Return(true));
  EXPECT_CALL(*timeline2, HasAnimations()).WillOnce(Return(true));
  EXPECT_CALL(*timeline1, AnimationsNeedingUpdateCount()).WillOnce(Return(3));
  EXPECT_CALL(*timeline2, AnimationsNeedingUpdateCount()).WillOnce(Return(2));
  EXPECT_CALL(*timeline1, ScheduleNextService());
  EXPECT_CALL(*timeline2, ScheduleNextService());

  document->GetFrame()->LocalFrameRoot().View()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  // Verify that animations count is correctly updated on animation host.
  cc::AnimationHost* host = document->View()->GetCompositorAnimationHost();
  EXPECT_EQ(5u, host->MainThreadAnimationsCount());
}

// Regression test for crbug.com/584278375: adding new triggers while updating
// compositor triggers must not invalidate iteration over the document's
// triggers set.
TEST_F(DocumentAnimationsTest,
       UpdateCompositorAnimationTriggersAllowsTriggerAdditionDuringUpdate) {
  DocumentAnimations& document_animations = document->GetDocumentAnimations();
  // AnimationTrigger::UpdateCompositorTrigger() only creates compositor
  // triggers for triggers that have animations.
  Animation* animation = document->Timeline().Play(nullptr);
  auto add_trigger = [&]() {
    // Constructing a trigger adds it to the document's triggers.
    auto* trigger = MakeGarbageCollected<MockTimelineTrigger>(*document);
    trigger->UpdateBehaviorMap(*animation, AnimationTrigger::Behavior::kPlay,
                               AnimationTrigger::Behavior::kPause);
    return trigger;
  };
  MockTimelineTrigger* trigger1 = add_trigger();
  MockTimelineTrigger* trigger2 = add_trigger();

  HeapVector<Member<MockTimelineTrigger>> added_triggers;
  EXPECT_CALL(*trigger1, CreateCompositorTrigger()).WillOnce([&]() {
    for (int i = 0; i < 64; ++i) {
      MockTimelineTrigger* added = add_trigger();
      EXPECT_CALL(*added, CreateCompositorTrigger()).Times(0);
      added_triggers.push_back(added);
    }
  });
  EXPECT_CALL(*trigger2, CreateCompositorTrigger());

  document_animations.UpdateCompositorAnimationTriggers(
      document->View()->GetPaintArtifactCompositor());
  EXPECT_EQ(66u, document_animations.GetTriggersForTesting().size());
}

// Regression test for crbug.com/584278375: adding new triggers while executing
// pending compositor notifications must not invalidate iteration over the
// document's triggers set.
TEST_F(DocumentAnimationsTest,
       ExecutePendingCompositorTriggerNotificationsAllowsTriggerAddition) {
  DocumentAnimations& document_animations = document->GetDocumentAnimations();
  auto add_trigger = [&]() {
    // Constructing a trigger adds it to the document's triggers.
    return MakeGarbageCollected<MockTimelineTrigger>(*document);
  };
  MockTimelineTrigger* trigger1 = add_trigger();
  MockTimelineTrigger* trigger2 = add_trigger();

  HeapVector<Member<MockTimelineTrigger>> added_triggers;
  EXPECT_CALL(*trigger1, ExecutePendingCompositorNotifications())
      .WillOnce([&]() {
        for (int i = 0; i < 64; ++i) {
          MockTimelineTrigger* added = add_trigger();
          EXPECT_CALL(*added, ExecutePendingCompositorNotifications()).Times(0);
          added_triggers.push_back(added);
        }
      });
  EXPECT_CALL(*trigger2, ExecutePendingCompositorNotifications());

  document_animations.ExecutePendingCompositorTriggerNotifications();
  EXPECT_EQ(66u, document_animations.GetTriggersForTesting().size());
}

}  // namespace blink
