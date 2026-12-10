// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/session_controller.h"

#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/dictation/callback_target.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/noop_session_ui.h"
#include "chrome/browser/dictation/test_util.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/editable_level.h"
#include "content/public/browser/focused_node_details.h"
#include "content/public/browser/global_dom_node_id.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "services/device/public/mojom/wake_lock.mojom.h"
#include "services/device/public/mojom/wake_lock_provider.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/dom/dom_node_id.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/events/blink/blink_event_util.h"
#include "ui/events/keycodes/keyboard_codes.h"

using ::testing::_;
using ::testing::Pointee;
using ::testing::Property;
using ::testing::Return;

namespace dictation {

namespace {

class ScopedMockInputEventObserver
    : public content::RenderWidgetHost::InputEventObserver {
 public:
  explicit ScopedMockInputEventObserver(content::RenderWidgetHost* host)
      : host_(host) {
    host_->AddInputEventObserver(this);
  }
  ~ScopedMockInputEventObserver() override {
    host_->RemoveInputEventObserver(this);
  }

  MOCK_METHOD(void,
              OnInputEvent,
              (const content::RenderWidgetHost& host,
               const blink::WebInputEvent& event,
               InputEventSource source),
              (override));

 private:
  raw_ptr<content::RenderWidgetHost> host_;
};

class DictationSessionControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  DictationSessionControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitAndEnableFeature(kDictation);
  }
  ~DictationSessionControllerTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ON_CALL(mock_delegate_, GetBrowserContext())
        .WillByDefault(Return(profile()));
    controller_ =
        std::make_unique<SessionController>(mock_delegate_, SessionParams());
  }

  void TearDown() override {
    controller_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  content::GlobalDOMNodeId MockTargetInMainFrame(int dom_node_id) {
    return content::GlobalDOMNodeId{main_rfh()->GetWeakDocumentPtr(),
                                    blink::DOMNodeIdType(dom_node_id)};
  }

  std::unique_ptr<Target> MakeDomTarget(const TargetDetails& details) {
    return std::make_unique<DomTarget>(details, /*show_partials=*/false);
  }

  DomTarget* current_dom_target() {
    Target* target = controller_->current_target_for_testing();
    CHECK(target);
    DomTarget* dom_target = target->AsDomTarget();
    CHECK(dom_target);
    return dom_target;
  }

  void SimulateElementInFrameFocused(content::RenderFrameHost* rfh) {
    content::FocusWebContentsOnFrame(
        content::WebContents::FromRenderFrameHost(rfh), rfh);
    content::RenderFrameHostTester::For(rfh)->SimulateFocusedElementChanged(
        /*is_editable_element=*/true, /*is_richly_editable_element=*/false);
  }

  void WaitForPostedTasks() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void FastForwardPastAutoSessionEnd() {
    task_environment()->FastForwardBy(kAutoSessionEndDelay.Get() +
                                      base::Milliseconds(1));
  }

  // Makes `stream_provider` report kTranscribing and notifies the controller.
  void SimulateStreamTranscribing(MockStreamProvider& stream_provider) {
    EXPECT_CALL(stream_provider, GetState())
        .WillRepeatedly(Return(StreamProvider::StreamState::kTranscribing));
    controller_->DidUpdateStreamProviderState(
        stream_provider, StreamProvider::StreamState::kInitializing);
  }

  int32_t GetActiveWakeLocks(device::mojom::WakeLockType type) {
    if (controller_) {
      controller_->FlushWakeLockForTesting();
    }
    base::test::TestFuture<int32_t> future;
    mock_delegate_.wake_lock_provider().GetActiveWakeLocksForTests(
        type, future.GetCallback());
    return future.Get();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<MockSessionControllerDelegate> mock_delegate_;
  std::unique_ptr<SessionController> controller_;
};

TEST_F(DictationSessionControllerTest, StartsInactive) {
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

// Test that starting and stopping a stream moves the controller into the
// appropriate state.
TEST_F(DictationSessionControllerTest, StreamAffectsState) {
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
}

// Test that starting a stream initializes the stream provider and binds it to
// the given target.
TEST_F(DictationSessionControllerTest, StartStreamInitializesStreamProvider) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  // Starting a stream should create a stream provider and bind it to the given
  // target.
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  EXPECT_CALL(*stream_provider_ptr, BindToTargetAndConnect(_)).Times(1);
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
}

// Test that ending a stream notifies the stream provider to stop.
TEST_F(DictationSessionControllerTest, EndStream) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());

  EXPECT_CALL(*stream_provider_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
}

// Test that calling EndDictationStream while the controller is in the
// kStreamInitializing state transitions the controller to kFinalizing.
TEST_F(DictationSessionControllerTest, EndStreamDuringInitialization) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  ASSERT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  EXPECT_CALL(*stream_provider_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
}

// Test that registering a callback receives state updates when the controller
// transitions states.
TEST_F(DictationSessionControllerTest, StateChangedCallback) {
  std::vector<SessionState> states;
  base::CallbackListSubscription subscription =
      controller_->AddSessionStateChangedCallback(base::BindLambdaForTesting(
          [&](SessionState state) { states.push_back(state); }));

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);

  EXPECT_THAT(states, testing::ElementsAre(SessionState::kStreamInitializing,
                                           SessionState::kFinalizing));
}

// Test that propagating state changes from the stream provider updates the
// controller's state accordingly.
TEST_F(DictationSessionControllerTest, StreamProviderStatePropagates) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Transition to transcribing.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  // Transition to complete.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));

  // Transitions to inactive are asynchronous.
  base::RunLoop run_loop;
  base::CallbackListSubscription subscription =
      controller_->AddSessionStateChangedCallback(
          base::BindLambdaForTesting([&](SessionState state) {
            if (state == SessionState::kInactive) {
              run_loop.Quit();
            }
          }));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
  run_loop.Run();

  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

// Test that propagating state changes for a failure
TEST_F(DictationSessionControllerTest, StreamProviderStatePropagatesFailure) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Transition to transcribing.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  // Transition to failure.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));

  // Transitions to inactive are asynchronous.
  base::RunLoop run_loop;
  base::CallbackListSubscription subscription =
      controller_->AddSessionStateChangedCallback(
          base::BindLambdaForTesting([&](SessionState state) {
            if (state == SessionState::kInactive) {
              run_loop.Quit();
            }
          }));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
  run_loop.Run();
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

// Test that stopping an active transcribing stream enters kFinalizing, and
// transitioning that stream to kComplete transitions the controller to
// kInactive.
TEST_F(DictationSessionControllerTest, FinalizeStreamToComplete) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Transition to transcribing.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  // End the stream. It should transition to kFinalizing.
  EXPECT_CALL(*stream_provider_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Transition the finalizing stream to complete.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

// Test that stopping an active transcribing stream enters kFinalizing, and
// transitioning that stream to kFailed transitions the controller to
// kInactive.
TEST_F(DictationSessionControllerTest, FinalizeStreamToFailed) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Transition to transcribing.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  // End the stream. It should transition to kFinalizing.
  EXPECT_CALL(*stream_provider_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Transition the finalizing stream to failed.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

// Test that once a stream is finalizing, a new stream can be started, which
// transitions the controller to kStreamInitializing.
TEST_F(DictationSessionControllerTest, StartNewStreamWhileFinalizing) {
  auto mock_stream_provider_1 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_1_ptr = mock_stream_provider_1.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_1)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Transition to transcribing.
  EXPECT_CALL(*stream_provider_1_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_1_ptr, StreamProvider::StreamState::kInitializing);

  // End the first stream. It should transition to kFinalizing.
  EXPECT_CALL(*stream_provider_1_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);

  // Start a second stream. This should be allowed and transition the
  // controller back to kStreamInitializing.
  auto mock_stream_provider_2 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_2_ptr = mock_stream_provider_2.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_2)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_EQ(controller_->attached_stream_provider(), stream_provider_2_ptr);

  // Transition the first stream to complete. This should have no effect as
  // there's an attached stream.
  EXPECT_CALL(*stream_provider_1_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_1_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Transition the second stream to kFailed now. This should now move the
  // controller to kInactive since there's no finalizing streams.
  EXPECT_CALL(*stream_provider_2_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_2_ptr, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

// Test that if multiple streams are finalizing at the same time, the
// controller state remains kFinalizing until all streams have completed.
TEST_F(DictationSessionControllerTest, MultipleFinalizingStreams) {
  // Start and end the first stream.
  auto mock_stream_provider_1 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_1_ptr = mock_stream_provider_1.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_1)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_CALL(*stream_provider_1_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Start and end the second stream.
  auto mock_stream_provider_2 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_2_ptr = mock_stream_provider_2.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_2)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_CALL(*stream_provider_2_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Transition the first stream to complete. The controller should remain
  // in kFinalizing.
  EXPECT_CALL(*stream_provider_1_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_1_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Transition the second stream to complete. The controller should now
  // transition to kInactive.
  EXPECT_CALL(*stream_provider_2_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_2_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

// Test that a stream provider that has been moved to the finalizing set
// cannot transition the controller state back to active states (kInitializing
// or kTranscribing) and those updates are ignored.
TEST_F(DictationSessionControllerTest, FinalizingStreamStateChangesIgnored) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // End the stream. It should transition to kFinalizing.
  EXPECT_CALL(*stream_provider_ptr, Stop(_));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Transition the finalizing stream to kTranscribing. This should be ignored.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Transition the finalizing stream to kInitializing. This should be ignored.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kInitializing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
}

// Test that a stream provider that is completely untracked (neither the
// attached provider nor in the finalizing set) sending state updates has
// absolutely no effect on the controller's state.
TEST_F(DictationSessionControllerTest, UntrackedStreamStateChangesIgnored) {
  testing::NiceMock<MockStreamProvider> untracked_stream_provider;
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);

  // Untracked provider transitions to kInitializing.
  ON_CALL(untracked_stream_provider, GetState())
      .WillByDefault(Return(StreamProvider::StreamState::kInitializing));
  controller_->DidUpdateStreamProviderState(
      untracked_stream_provider, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);

  // Untracked provider transitions to kTranscribing.
  ON_CALL(untracked_stream_provider, GetState())
      .WillByDefault(Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      untracked_stream_provider, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);

  // Untracked provider transitions to kComplete.
  ON_CALL(untracked_stream_provider, GetState())
      .WillByDefault(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      untracked_stream_provider, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);

  // Untracked provider transitions to kFailed.
  ON_CALL(untracked_stream_provider, GetState())
      .WillByDefault(Return(StreamProvider::StreamState::kFailed));
  controller_->DidUpdateStreamProviderState(
      untracked_stream_provider, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
}

TEST_F(DictationSessionControllerTest, DoNotEndStreamOnNonUserFocusChange) {
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  for (auto focus_type :
       {blink::mojom::FocusType::kNone, blink::mojom::FocusType::kScript}) {
    content::FocusedNodeDetails details;
    details.focus_type = focus_type;
    details.editable_level = content::EditableLevel::kPlaintextEditable;
    details.global_dom_node_id = MockTargetInMainFrame(1);

    current_dom_target()->OnFocusChangedInPage(details);
    // Stream should remain active.
    EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
    EXPECT_NE(controller_->attached_stream_provider(), nullptr);
  }
}

TEST_F(DictationSessionControllerTest, EndStreamOnFocusNonEditableNode) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());

  EXPECT_CALL(*stream_provider_ptr, Stop(_));
  content::FocusedNodeDetails details;
  details.focus_type = blink::mojom::FocusType::kMouse;
  details.editable_level = content::EditableLevel::kNotEditable;
  details.global_dom_node_id = MockTargetInMainFrame(1);

  current_dom_target()->OnFocusChangedInPage(details);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
}

TEST_F(DictationSessionControllerTest, EndStreamOnFocusOtherEditableNode) {
  auto mock_stream_provider_1 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_1_ptr = mock_stream_provider_1.get();

  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_1)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());

  EXPECT_CALL(*stream_provider_1_ptr, Stop(_));
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_)).Times(0);

  content::FocusedNodeDetails details;
  details.focus_type = blink::mojom::FocusType::kMouse;
  details.editable_level = content::EditableLevel::kRichlyEditable;
  details.global_dom_node_id = MockTargetInMainFrame(1);

  current_dom_target()->OnFocusChangedInPage(details);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
}

// Test that transitioning an active stream provider to a failure state
// calls OnError on the UI.
TEST_F(DictationSessionControllerTest, ActiveStreamFailureOnErrorCalled) {
  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  MockSessionUi* ui_ptr = mock_ui.get();
  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce(Return(std::move(mock_ui)));
  controller_->ResetUi();

  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());

  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));
  EXPECT_CALL(*ui_ptr, OnError(SessionUi::StreamType::kAttached, _));

  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
}

// Test that transitioning a completed stream provider to a failure state
// does not call OnError on the UI.
TEST_F(DictationSessionControllerTest, CompletedStreamFailureOnErrorNotCalled) {
  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  MockSessionUi* ui_ptr = mock_ui.get();
  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce(Return(std::move(mock_ui)));
  controller_->ResetUi();

  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());

  // First transition to complete.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);

  // Now transition to failed. OnError should not be called.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));
  EXPECT_CALL(*ui_ptr, OnError(_, _)).Times(0);

  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kComplete);
}

// Test that UpdateAudioLevel propagates to the UI.
TEST_F(DictationSessionControllerTest, UpdateAudioLevelPropagatesToUi) {
  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  MockSessionUi* ui_ptr = mock_ui.get();
  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce(Return(std::move(mock_ui)));
  controller_->ResetUi();

  EXPECT_CALL(*ui_ptr, UpdateAudioLevel(0.8f));
  controller_->UpdateAudioLevel(0.8f);
}

TEST_F(DictationSessionControllerTest,
       FinalizeAndShutdownSessionEndedAfterFinalization) {
  controller_->ResetUi();

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  auto* stream_provider = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider, nullptr);

  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider), GetState())
      .WillRepeatedly(
          testing::Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  controller_->FinalizeAndShutdown(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Complete stream finalization and verify EndSession is called on delegate.
  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider), GetState())
      .WillRepeatedly(testing::Return(StreamProvider::StreamState::kComplete));
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });

  controller_->DidUpdateStreamProviderState(
      *stream_provider, StreamProvider::StreamState::kTranscribing);
  FastForwardPastAutoSessionEnd();
  WaitForPostedTasks();

  EXPECT_EQ(controller_, nullptr);
}

TEST_F(DictationSessionControllerTest,
       FinalizeAndShutdownNewStreamAbortsEndSession) {
  controller_->ResetUi();

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  auto* stream_provider1 = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider1, nullptr);

  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider1), GetState())
      .WillRepeatedly(
          testing::Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider1, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  // Call FinalizeAndShutdown, placing stream 1 in finalization.
  controller_->FinalizeAndShutdown(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // While stream 1 is finalizing, start a new stream (stream 2).
  controller_->StartDictationStream(
      MakeDomTarget(EmptyTarget()),
      DictationStreamStartTrigger::kContextMenuExistingSession,
      base::TimeTicks::Now());
  auto* stream_provider2 = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider2, nullptr);
  EXPECT_NE(stream_provider1, stream_provider2);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Complete finalization on stream 1 and verify EndSession is NOT called.
  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider1), GetState())
      .WillRepeatedly(testing::Return(StreamProvider::StreamState::kComplete));
  EXPECT_CALL(mock_delegate_, EndSession()).Times(0);

  controller_->DidUpdateStreamProviderState(
      *stream_provider1, StreamProvider::StreamState::kTranscribing);
  WaitForPostedTasks();

  EXPECT_NE(controller_, nullptr);
  EXPECT_EQ(controller_->attached_stream_provider(), stream_provider2);
}

TEST_F(DictationSessionControllerTest, EndStreamOnTextInputInEditable) {
  SimulateElementInFrameFocused(main_rfh());

  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  blink::WebKeyboardEvent key_event(blink::WebInputEvent::Type::kRawKeyDown,
                                    blink::WebInputEvent::kNoModifiers,
                                    base::TimeTicks::Now());
  key_event.windows_key_code = ui::VKEY_A;
  key_event.text[0] = 'a';
  current_dom_target()->DidGetUserInteraction(key_event);

  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
}

TEST_F(DictationSessionControllerTest, DoNotEndStreamOnModifiersOrNonText) {
  SimulateElementInFrameFocused(main_rfh());

  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  blink::WebKeyboardEvent mod_event(blink::WebInputEvent::Type::kRawKeyDown,
                                    blink::WebInputEvent::kControlKey,
                                    base::TimeTicks::Now());
  mod_event.windows_key_code = ui::VKEY_CONTROL;
  current_dom_target()->DidGetUserInteraction(mod_event);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  blink::WebKeyboardEvent shortcut_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kControlKey, base::TimeTicks::Now());
  shortcut_event.windows_key_code = ui::VKEY_A;
  shortcut_event.text[0] = 1;  // Ctrl+A produces a control character.
  current_dom_target()->DidGetUserInteraction(shortcut_event);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  blink::WebKeyboardEvent arrow_event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());
  arrow_event.windows_key_code = ui::VKEY_RIGHT;
  current_dom_target()->DidGetUserInteraction(arrow_event);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  blink::WebKeyboardEvent tab_event(blink::WebInputEvent::Type::kRawKeyDown,
                                    blink::WebInputEvent::kNoModifiers,
                                    base::TimeTicks::Now());
  tab_event.windows_key_code = ui::VKEY_TAB;
  tab_event.text[0] = 9;  // Tab control character.
  current_dom_target()->DidGetUserInteraction(tab_event);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  // Don't mistake the focus on inactive dialogs shortcut as typing.
  ui::Accelerator focus_popup_accelerator;
  ASSERT_TRUE(GetAcceleratorForCommandId(
      IDC_FOCUS_INACTIVE_POPUP_FOR_ACCESSIBILITY, &focus_popup_accelerator));
  blink::WebKeyboardEvent focus_popup_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      ui::EventFlagsToWebEventModifiers(focus_popup_accelerator.modifiers()),
      base::TimeTicks::Now());
  focus_popup_event.windows_key_code = focus_popup_accelerator.key_code();
  focus_popup_event.text[0] = 'A';
  current_dom_target()->DidGetUserInteraction(focus_popup_event);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);
}

TEST_F(DictationSessionControllerTest, EndStreamOnEnterInEditable) {
  SimulateElementInFrameFocused(main_rfh());

  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  content::RenderWidgetHost* rwh = main_rfh()->GetRenderWidgetHost();
  ScopedMockInputEventObserver input_observer(rwh);

  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  // Pressing Enter while dictating in an editable element should end the stream
  // with kEnterKey and suppress the RawKeyDown, Char, and KeyUp events.
  EXPECT_CALL(*stream_provider_ptr, Stop(DictationStreamEndTrigger::kEnterKey));
  EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(0);
  ForwardEnterKeyPress(rwh, blink::WebInputEvent::kNoModifiers);

  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
  testing::Mock::VerifyAndClearExpectations(&input_observer);

  // Once the stream has ended, subsequent Enter presses should be forwarded.
  EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(3);
  ForwardEnterKeyPress(rwh, blink::WebInputEvent::kNoModifiers);
}

TEST_F(DictationSessionControllerTest, EndStreamOnNumpadEnterInEditable) {
  SimulateElementInFrameFocused(main_rfh());

  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  content::RenderWidgetHost* rwh = main_rfh()->GetRenderWidgetHost();
  ScopedMockInputEventObserver input_observer(rwh);

  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());

  // Non-key modifier flags like kIsKeyPad and lock states should still end the
  // stream and suppress the Enter press.
  EXPECT_CALL(*stream_provider_ptr, Stop(DictationStreamEndTrigger::kEnterKey));
  EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(0);
  ForwardEnterKeyPress(rwh, blink::WebInputEvent::kIsKeyPad |
                                blink::WebInputEvent::kCapsLockOn |
                                blink::WebInputEvent::kNumLockOn);

  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
}

TEST_F(DictationSessionControllerTest,
       DoNotEndStreamOrSuppressModifiedOrNonEnterKey) {
  SimulateElementInFrameFocused(main_rfh());

  content::RenderWidgetHost* rwh = main_rfh()->GetRenderWidgetHost();
  ScopedMockInputEventObserver input_observer(rwh);

  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());

  for (int modifier :
       {blink::WebInputEvent::kShiftKey, blink::WebInputEvent::kControlKey,
        blink::WebInputEvent::kAltKey, blink::WebInputEvent::kMetaKey}) {
    EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(3);
    ForwardEnterKeyPress(rwh, modifier);
    EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
    EXPECT_NE(controller_->attached_stream_provider(), nullptr);
    testing::Mock::VerifyAndClearExpectations(&input_observer);
  }

  // Non-Enter keys should not be consumed by the key press callback.
  input::NativeWebKeyboardEvent arrow_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
  arrow_event.windows_key_code = ui::VKEY_RIGHT;
  arrow_event.skip_if_unhandled = false;
  EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(1);
  rwh->ForwardKeyboardEvent(arrow_event);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);
}

TEST_F(DictationSessionControllerTest,
       KeyPressCallbackUnregisteredWhenStreamCompletes) {
  SimulateElementInFrameFocused(main_rfh());

  content::RenderWidgetHost* rwh = main_rfh()->GetRenderWidgetHost();
  ScopedMockInputEventObserver input_observer(rwh);

  // Start stream 1 and complete it directly via stream state update.
  auto mock_stream_provider_1 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_1_ptr = mock_stream_provider_1.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_1)));
  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());

  EXPECT_CALL(*stream_provider_1_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_1_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);

  // Enter should be forwarded when no stream is active.
  EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(3);
  ForwardEnterKeyPress(rwh, blink::WebInputEvent::kNoModifiers);
  testing::Mock::VerifyAndClearExpectations(&input_observer);

  // Starting a second stream on the same frame should cleanly re-register the
  // callback and suppress Enter.
  auto mock_stream_provider_2 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_2_ptr = mock_stream_provider_2.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_2)));
  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kContextMenuExistingSession,
      base::TimeTicks::Now());

  EXPECT_CALL(*stream_provider_2_ptr,
              Stop(DictationStreamEndTrigger::kEnterKey));
  EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(0);
  ForwardEnterKeyPress(rwh, blink::WebInputEvent::kNoModifiers);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
}

TEST_F(DictationSessionControllerTest, EscapeEndsActiveStreamElseEndsSession) {
  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  auto* stream_provider = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider, nullptr);

  blink::WebKeyboardEvent esc_event(blink::WebInputEvent::Type::kRawKeyDown,
                                    blink::WebInputEvent::kNoModifiers,
                                    base::TimeTicks::Now());
  esc_event.windows_key_code = ui::VKEY_ESCAPE;

  // The first escape press ends the active stream.
  current_dom_target()->DidGetUserInteraction(esc_event);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);

  // Complete finalization and verify the session does not shut down.
  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider), GetState())
      .WillRepeatedly(testing::Return(StreamProvider::StreamState::kComplete));
  EXPECT_CALL(mock_delegate_, EndSession()).Times(0);

  controller_->DidUpdateStreamProviderState(
      *stream_provider, StreamProvider::StreamState::kTranscribing);
  WaitForPostedTasks();

  ASSERT_NE(controller_, nullptr);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);

  // The second escape press with no active stream ends the session.
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });
  current_dom_target()->DidGetUserInteraction(esc_event);
  WaitForPostedTasks();

  EXPECT_EQ(controller_, nullptr);
}

TEST_F(DictationSessionControllerTest, WebContentsDestroyedEndsSession) {
  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  MockSessionUi* ui_ptr = mock_ui.get();
  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce(Return(std::move(mock_ui)));
  controller_->ResetUi();

  std::unique_ptr<content::WebContents> overlay_contents =
      CreateTestWebContents();
  content::GlobalDOMNodeId target_id{
      overlay_contents->GetPrimaryMainFrame()->GetWeakDocumentPtr(),
      blink::DOMNodeIdType(1)};
  controller_->StartDictationStream(MakeDomTarget(TargetDetails(target_id)),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  EXPECT_CALL(*ui_ptr, OnStopped());
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });

  overlay_contents.reset();
  WaitForPostedTasks();

  EXPECT_EQ(controller_, nullptr);
}

// Test that ending the session mid-stream stops the stream, then enters kEnded
// before the delegate destroys the session.
TEST_F(DictationSessionControllerTest, EndSessionMidStreamEntersEndedState) {
  base::HistogramTester histogram_tester;
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  auto* stream_provider =
      static_cast<MockStreamProvider*>(controller_->attached_stream_provider());
  ASSERT_NE(stream_provider, nullptr);
  ASSERT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  std::vector<SessionState> states;
  base::CallbackListSubscription subscription =
      controller_->AddSessionStateChangedCallback(base::BindLambdaForTesting(
          [&states](SessionState state) { states.push_back(state); }));
  EXPECT_CALL(*stream_provider, Stop(DictationStreamEndTrigger::kDestructor));
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    EXPECT_EQ(controller_->GetState(), SessionState::kEnded);
    controller_.reset();
  });

  controller_->HostTabDidClose();

  EXPECT_EQ(controller_, nullptr);
  EXPECT_THAT(states, testing::ElementsAre(SessionState::kFinalizing,
                                           SessionState::kEnded));
  // As before kEnded existed, ending before listening counts as abandoning.
  histogram_tester.ExpectTotalCount(
      kStreamAbandonedBeforeListeningHistogramName, 1);
}

// Test that ending an idle session goes straight to kEnded.
TEST_F(DictationSessionControllerTest, EndIdleSessionEntersEndedState) {
  ASSERT_EQ(controller_->GetState(), SessionState::kInactive);
  std::vector<SessionState> states;
  base::CallbackListSubscription subscription =
      controller_->AddSessionStateChangedCallback(base::BindLambdaForTesting(
          [&states](SessionState state) { states.push_back(state); }));
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });

  controller_->HostTabDidClose();

  EXPECT_EQ(controller_, nullptr);
  EXPECT_THAT(states, testing::ElementsAre(SessionState::kEnded));
}

TEST_F(DictationSessionControllerTest,
       AutoSessionEndDelayedShutdownFiresAfterDelay) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kDictation, {{"auto_session_end_delay", "750ms"}}}}, {});

  controller_->ResetUi();

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  auto* stream_provider = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider, nullptr);

  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider), GetState())
      .WillRepeatedly(
          testing::Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider), GetState())
      .WillRepeatedly(testing::Return(StreamProvider::StreamState::kComplete));
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });

  controller_->DidUpdateStreamProviderState(
      *stream_provider, StreamProvider::StreamState::kTranscribing);
  WaitForPostedTasks();

  // After the stream ends, the session should automatically end after the set
  // delay.
  ASSERT_NE(controller_, nullptr);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
  EXPECT_TRUE(controller_->is_auto_session_end_timer_running_for_testing());
  FastForwardPastAutoSessionEnd();
  EXPECT_EQ(controller_, nullptr);
}

TEST_F(DictationSessionControllerTest,
       AutoSessionEndDelayedShutdownCancelledByNewStream) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kDictation, {{"auto_session_end_delay", "750ms"}}}}, {});

  controller_->ResetUi();

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  auto* stream_provider1 = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider1, nullptr);

  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider1), GetState())
      .WillRepeatedly(
          testing::Return(StreamProvider::StreamState::kTranscribing));
  controller_->DidUpdateStreamProviderState(
      *stream_provider1, StreamProvider::StreamState::kInitializing);
  EXPECT_EQ(controller_->GetState(), SessionState::kTranscribing);

  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider1), GetState())
      .WillRepeatedly(testing::Return(StreamProvider::StreamState::kComplete));
  EXPECT_CALL(mock_delegate_, EndSession()).Times(0);

  controller_->DidUpdateStreamProviderState(
      *stream_provider1, StreamProvider::StreamState::kTranscribing);
  WaitForPostedTasks();

  // With the stream ended, we'll automatically end the session after the delay.
  ASSERT_NE(controller_, nullptr);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
  EXPECT_TRUE(controller_->is_auto_session_end_timer_running_for_testing());

  // Advance time, but not enough for the timer to expire.
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_TRUE(controller_->is_auto_session_end_timer_running_for_testing());

  // Within the delay window, the user starts a new stream.
  controller_->StartDictationStream(
      MakeDomTarget(EmptyTarget()),
      DictationStreamStartTrigger::kHotkeyToggleExistingSession,
      base::TimeTicks::Now());
  auto* stream_provider2 = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider2, nullptr);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Delayed shutdown should be cancelled.
  EXPECT_FALSE(controller_->is_auto_session_end_timer_running_for_testing());
  FastForwardPastAutoSessionEnd();
  EXPECT_NE(controller_, nullptr);
  EXPECT_EQ(controller_->attached_stream_provider(), stream_provider2);
}

// Test that the time from starting a stream until it starts transcribing is
// recorded.
TEST_F(DictationSessionControllerTest, RecordsStreamStartLatency) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  task_environment()->FastForwardBy(base::Milliseconds(350));
  histogram_tester.ExpectTotalCount(kStreamStartLatencyHistogramName, 0);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamListeningActionName), 0);

  SimulateStreamTranscribing(*stream_provider_ptr);
  ASSERT_EQ(controller_->GetState(), SessionState::kTranscribing);

  histogram_tester.ExpectUniqueTimeSample(kStreamStartLatencyHistogramName,
                                          base::Milliseconds(350), 1);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamListeningActionName), 1);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamCancelledActionName), 0);
}

// Test that the latency is measured from the provided trigger time rather than
// when the stream is created.
TEST_F(DictationSessionControllerTest, StreamStartLatencyUsesTriggerTime) {
  base::HistogramTester histogram_tester;
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  const base::TimeTicks trigger_time = base::TimeTicks::Now();
  task_environment()->FastForwardBy(base::Milliseconds(100));
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    trigger_time);
  task_environment()->FastForwardBy(base::Milliseconds(200));

  SimulateStreamTranscribing(*stream_provider_ptr);

  histogram_tester.ExpectUniqueTimeSample(kStreamStartLatencyHistogramName,
                                          base::Milliseconds(300), 1);
}

// Test that a stream that ends before it starts transcribing records the time
// until it was abandoned, and no start latency.
TEST_F(DictationSessionControllerTest,
       RecordsStreamAbandonedBeforeListeningIfEndedBeforeTranscribing) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  task_environment()->FastForwardBy(base::Seconds(2));
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  ASSERT_EQ(controller_->GetState(), SessionState::kFinalizing);

  histogram_tester.ExpectUniqueTimeSample(
      kStreamAbandonedBeforeListeningHistogramName, base::Seconds(2), 1);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamCancelledActionName), 1);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamListeningActionName), 0);

  // A late transcribing update from the now-finalizing provider must not
  // record anything further.
  SimulateStreamTranscribing(*stream_provider_ptr);

  histogram_tester.ExpectTotalCount(kStreamStartLatencyHistogramName, 0);
  histogram_tester.ExpectTotalCount(
      kStreamAbandonedBeforeListeningHistogramName, 1);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamListeningActionName), 0);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamCancelledActionName), 1);
}

// Test that a stream that fails before it starts transcribing is recorded as
// abandoned.
TEST_F(DictationSessionControllerTest,
       RecordsStreamAbandonedBeforeListeningOnFailure) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  task_environment()->FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kInitializing);
  ASSERT_EQ(controller_->GetState(), SessionState::kInactive);

  histogram_tester.ExpectUniqueTimeSample(
      kStreamAbandonedBeforeListeningHistogramName, base::Milliseconds(500), 1);
  histogram_tester.ExpectTotalCount(kStreamStartLatencyHistogramName, 0);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamCancelledActionName), 1);
  EXPECT_EQ(user_action_tester.GetActionCount(kStreamListeningActionName), 0);
}

// Test that latency is recorded once per stream, using each stream's own start
// time.
TEST_F(DictationSessionControllerTest, StreamStartLatencyRecordedPerStream) {
  base::HistogramTester histogram_tester;
  auto mock_stream_provider_1 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_1_ptr = mock_stream_provider_1.get();
  auto mock_stream_provider_2 =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_2_ptr = mock_stream_provider_2.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider_1)))
      .WillOnce(Return(std::move(mock_stream_provider_2)));

  // First stream: 400ms to start transcribing.
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  task_environment()->FastForwardBy(base::Milliseconds(400));
  SimulateStreamTranscribing(*stream_provider_1_ptr);
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  ASSERT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Second stream: 50ms to start transcribing.
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kFocusChange,
                                    base::TimeTicks::Now());
  task_environment()->FastForwardBy(base::Milliseconds(50));
  SimulateStreamTranscribing(*stream_provider_2_ptr);
  ASSERT_EQ(controller_->GetState(), SessionState::kTranscribing);

  histogram_tester.ExpectTotalCount(kStreamStartLatencyHistogramName, 2);
  histogram_tester.ExpectTimeBucketCount(kStreamStartLatencyHistogramName,
                                         base::Milliseconds(400), 1);
  histogram_tester.ExpectTimeBucketCount(kStreamStartLatencyHistogramName,
                                         base::Milliseconds(50), 1);
  // Ending the first stream after it started transcribing is not an abandon.
  histogram_tester.ExpectTotalCount(
      kStreamAbandonedBeforeListeningHistogramName, 0);
}

// Test that a display wake lock is held whenever the session is not kInactive
// (including kStreamInitializing, kTranscribing, and kFinalizing), and released
// once the session returns to kInactive.
TEST_F(DictationSessionControllerTest, WakeLockHeldWhileSessionActive) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  ASSERT_EQ(controller_->GetState(), SessionState::kInactive);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 0);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventAppSuspension),
      0);

  // Starting a stream enters kStreamInitializing and acquires the wake lock.
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  ASSERT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 1);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventAppSuspension),
      0);

  // Entering kTranscribing keeps the wake lock active.
  SimulateStreamTranscribing(*stream_provider_ptr);
  ASSERT_EQ(controller_->GetState(), SessionState::kTranscribing);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 1);

  // Ending the stream enters kFinalizing and keeps the wake lock active.
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);
  ASSERT_EQ(controller_->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 1);

  // Completing finalization enters kInactive and releases the wake lock.
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
  ASSERT_EQ(controller_->GetState(), SessionState::kInactive);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 0);
}

// Test that the wake lock is released if the stream fails directly into
// kInactive.
TEST_F(DictationSessionControllerTest, WakeLockReleasedOnStreamFailure) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  ASSERT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 1);

  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kInitializing);
  ASSERT_EQ(controller_->GetState(), SessionState::kInactive);
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 0);
}

// Test that destroying the SessionController while active releases the wake
// lock.
TEST_F(DictationSessionControllerTest, WakeLockReleasedOnDestruction) {
  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  SimulateStreamTranscribing(*stream_provider_ptr);
  ASSERT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 1);

  controller_.reset();
  WaitForPostedTasks();
  EXPECT_EQ(
      GetActiveWakeLocks(device::mojom::WakeLockType::kPreventDisplaySleep), 0);
}

TEST_F(DictationSessionControllerTest, ResetUiCallsDelegateCreateUi) {
  SessionParams params;
  params.entry_point = DictationSessionEntryPoint::kSelectionOverlay;
  controller_ =
      std::make_unique<SessionController>(mock_delegate_, std::move(params));
  EXPECT_EQ(controller_->params().entry_point,
            DictationSessionEntryPoint::kSelectionOverlay);

  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  MockSessionUi* ui_ptr = mock_ui.get();
  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce(Return(std::move(mock_ui)));
  controller_->ResetUi();
  EXPECT_EQ(controller_->ui(), ui_ptr);
}

class FakeTarget final : public Target {
 public:
  explicit FakeTarget(bool* destroyed = nullptr) : destroyed_(destroyed) {}
  ~FakeTarget() override {
    if (destroyed_) {
      *destroyed_ = true;
    }
  }

  void SetComposition(const std::u16string& text, bool is_final) override {}
  void CommitComposition(const std::u16string& text,
                         base::OnceClosure on_commit_complete) override {}
  tabs::TabInterface* GetHostTab() const override { return nullptr; }
  void SetDelegate(Delegate* delegate) override { delegate_ = delegate; }
  void SetStreamActive(bool active) override { stream_active_ = active; }

  Delegate* delegate() const { return delegate_; }
  bool stream_active() const { return stream_active_; }

 private:
  raw_ptr<bool> destroyed_;
  raw_ptr<Delegate> delegate_ = nullptr;
  bool stream_active_ = false;
};

TEST_F(DictationSessionControllerTest,
       TargetDelegateCallbacksControlStreamAndSessionLifecycle) {
  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  MockSessionUi* ui_ptr = mock_ui.get();
  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce(Return(std::move(mock_ui)));
  controller_->ResetUi();

  auto fake_target = std::make_unique<FakeTarget>();
  FakeTarget* target_ptr = fake_target.get();

  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));

  controller_->StartDictationStream(std::move(fake_target),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  EXPECT_EQ(target_ptr->delegate(), controller_.get());
  EXPECT_TRUE(target_ptr->stream_active());

  // Requesting stream end stops the attached stream and clears active flag.
  EXPECT_CALL(*stream_provider_ptr,
              Stop(DictationStreamEndTrigger::kEscapeKey));
  target_ptr->delegate()->OnTargetRequestEndStream(
      DictationStreamEndTrigger::kEscapeKey);
  EXPECT_FALSE(target_ptr->stream_active());
  EXPECT_EQ(controller_->GetState(), SessionState::kFinalizing);

  // Completing finalization detaches target from provider while keeping the
  // target alive with its delegate set as `idle_target_`.
  EXPECT_CALL(*stream_provider_ptr, DetachTarget()).Times(1);
  EXPECT_CALL(*stream_provider_ptr, GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kComplete));
  controller_->DidUpdateStreamProviderState(
      *stream_provider_ptr, StreamProvider::StreamState::kTranscribing);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
  EXPECT_EQ(target_ptr->delegate(), controller_.get());

  // Target invalidation stops the UI and schedules session end.
  EXPECT_CALL(*ui_ptr, OnStopped());
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });
  target_ptr->delegate()->OnTargetInvalidated();
  WaitForPostedTasks();
  EXPECT_EQ(controller_, nullptr);
}

TEST_F(DictationSessionControllerTest,
       StartDictationStreamSynchronousFailureInBindToTargetAndConnect) {
  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  MockSessionUi* ui_ptr = mock_ui.get();
  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce(Return(std::move(mock_ui)));
  controller_->ResetUi();

  bool target_destroyed = false;
  auto fake_target = std::make_unique<FakeTarget>(&target_destroyed);
  FakeTarget* target_ptr = fake_target.get();

  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  ON_CALL(*stream_provider_ptr, GetState())
      .WillByDefault(Return(StreamProvider::StreamState::kFailed));
  EXPECT_CALL(*stream_provider_ptr, DetachTarget()).Times(1);

  {
    testing::InSequence seq;
    EXPECT_CALL(*ui_ptr, OnStartedStream(_));
    EXPECT_CALL(*stream_provider_ptr, BindToTargetAndConnect(_))
        .WillOnce([this, stream_provider_ptr](Target&) {
          controller_->DidUpdateStreamProviderState(
              *stream_provider_ptr, StreamProvider::StreamState::kInitializing,
              StreamErrorReason::kUnknown);
        });
    EXPECT_CALL(*ui_ptr, OnError(SessionUi::StreamType::kAttached,
                                 StreamErrorReason::kUnknown));
  }

  controller_->StartDictationStream(std::move(fake_target),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());

  EXPECT_FALSE(target_destroyed);
  EXPECT_EQ(controller_->GetState(), SessionState::kInactive);
  EXPECT_EQ(controller_->attached_stream_provider(), nullptr);
  EXPECT_EQ(target_ptr->delegate(), controller_.get());
  EXPECT_FALSE(target_ptr->stream_active());

  // Destroying the controller before `PurgeToDeleteStreamProviders()` runs must
  // not call `DetachTarget()` a second time on already-detached providers.
  controller_.reset();
  EXPECT_TRUE(target_destroyed);
}

TEST_F(DictationSessionControllerTest,
       CallbackTargetDoesNotObserveWebContentsInputOrEnterKey) {
  SimulateElementInFrameFocused(main_rfh());

  controller_->StartDictationStream(
      std::make_unique<CallbackTarget>(/*host_tab=*/nullptr, std::nullopt,
                                       base::DoNothing(), base::NullCallback()),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());
  ASSERT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Enter must not end the stream or be suppressed for non-DOM targets.
  {
    content::RenderWidgetHost* rwh = main_rfh()->GetRenderWidgetHost();
    ScopedMockInputEventObserver input_observer(rwh);
    EXPECT_CALL(input_observer, OnInputEvent(_, _, _)).Times(3);
    ForwardEnterKeyPress(rwh, blink::WebInputEvent::kNoModifiers);
  }
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_NE(controller_->attached_stream_provider(), nullptr);

  // Destroying the page WebContents does not invalidate a CallbackTarget.
  EXPECT_CALL(mock_delegate_, EndSession()).Times(0);
  DeleteContents();
  WaitForPostedTasks();
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
}

TEST_F(DictationSessionControllerTest, CustomTargetClearsLastUsedTargetId) {
  controller_->StartDictationStream(
      MakeDomTarget(TargetDetails(MockTargetInMainFrame(1))),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());
  ASSERT_TRUE(controller_->last_used_target_id().has_value());
  controller_->EndDictationStream(DictationStreamEndTrigger::kTest);

  auto mock_stream_provider =
      std::make_unique<testing::NiceMock<MockStreamProvider>>();
  MockStreamProvider* stream_provider_ptr = mock_stream_provider.get();
  EXPECT_CALL(mock_delegate_, CreateStreamProvider(_))
      .WillOnce(Return(std::move(mock_stream_provider)));
  EXPECT_CALL(*stream_provider_ptr, BindToTargetAndConnect(_)).Times(1);

  controller_->StartDictationStream(
      std::make_unique<CallbackTarget>(/*host_tab=*/nullptr, std::nullopt,
                                       base::DoNothing(), base::NullCallback()),
      DictationStreamStartTrigger::kSessionStart, base::TimeTicks::Now());
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);
  EXPECT_EQ(controller_->last_used_target_id(), std::nullopt);
}

TEST_F(DictationSessionControllerTest,
       ZeroAutoSessionEndDelayEndsImmediatelyOnComplete) {
  class ZeroDelaySessionUi final : public SessionUi {
   public:
    void OnError(StreamType stream_type, StreamErrorReason reason) override {}
    void OnStopped() override {}
    void UpdateAudioLevel(float audio_level) override {}
    void OnStartedStream(content::GlobalDOMNodeId target_id) override {}
    bool ShouldShowTabIndicator() const override { return false; }
    bool ShouldRegisterGlobalHotkey() const override { return false; }
    base::TimeDelta GetAutoSessionEndDelay() const override {
      return base::TimeDelta();
    }
  };

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kDictation, {{"auto_session_end_delay", "750ms"}}}}, {});

  EXPECT_CALL(mock_delegate_, CreateUi(_)).WillOnce([]() {
    return std::make_unique<ZeroDelaySessionUi>();
  });
  controller_->ResetUi();

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  auto* stream_provider = controller_->attached_stream_provider();
  ASSERT_NE(stream_provider, nullptr);

  EXPECT_CALL(static_cast<MockStreamProvider&>(*stream_provider), GetState())
      .WillRepeatedly(Return(StreamProvider::StreamState::kFailed));
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });

  controller_->DidUpdateStreamProviderState(
      *stream_provider, StreamProvider::StreamState::kInitializing);
  // Without FastForwardBy, the 0ms timer completes on the next posted task.
  WaitForPostedTasks();
  EXPECT_EQ(controller_, nullptr);
}

TEST_F(DictationSessionControllerTest,
       NoopSessionUiPolicyHooksAndTabDetachLifecycle) {
  tabs::MockTabInterface tab;
  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      tab_detach_callbacks;
  ON_CALL(tab, RegisterWillDetach(_))
      .WillByDefault([&](tabs::TabInterface::WillDetach cb) {
        return tab_detach_callbacks.Add(std::move(cb));
      });

  EXPECT_CALL(mock_delegate_, CreateUi(_))
      .WillOnce([&](SessionController& controller) {
        return std::make_unique<NoopSessionUi>(tab, controller);
      });
  controller_->ResetUi();

  ASSERT_NE(controller_->ui(), nullptr);
  EXPECT_FALSE(controller_->ui()->ShouldShowTabIndicator());
  EXPECT_FALSE(controller_->ui()->ShouldRegisterGlobalHotkey());
  EXPECT_EQ(controller_->ui()->GetAutoSessionEndDelay(), base::TimeDelta());

  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  ASSERT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Moving the tab to another window must not end the session.
  EXPECT_CALL(mock_delegate_, EndSession()).Times(0);
  tab_detach_callbacks.Notify(
      &tab, tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  ASSERT_NE(controller_, nullptr);
  EXPECT_EQ(controller_->GetState(), SessionState::kStreamInitializing);

  // Deleting the host tab ends the session synchronously.
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });
  tab_detach_callbacks.Notify(&tab, tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(controller_, nullptr);
}

TEST_F(DictationSessionControllerTest,
       EndSessionSynchronouslyForwardsCustomTrigger) {
  controller_->StartDictationStream(MakeDomTarget(EmptyTarget()),
                                    DictationStreamStartTrigger::kSessionStart,
                                    base::TimeTicks::Now());
  auto* stream_provider =
      static_cast<MockStreamProvider*>(controller_->attached_stream_provider());
  ASSERT_NE(stream_provider, nullptr);

  EXPECT_CALL(*stream_provider, Stop(DictationStreamEndTrigger::kCancelButton));
  EXPECT_CALL(mock_delegate_, EndSession()).WillOnce([this]() {
    controller_.reset();
  });

  controller_->EndSessionSynchronously(
      DictationStreamEndTrigger::kCancelButton);
  EXPECT_EQ(controller_, nullptr);
}

}  // namespace

}  // namespace dictation
