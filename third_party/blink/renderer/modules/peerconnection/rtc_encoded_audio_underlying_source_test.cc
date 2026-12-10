// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_encoded_audio_underlying_source.h"

#include <memory>

#include "base/run_loop.h"
#include "base/task/thread_pool.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream_read_result.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_encoded_audio_frame.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller_with_script_scope.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_encoded_audio_frame.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_encoded_audio_receiver_source_optimizer.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_encoded_audio_sender_source_optimizer.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/webrtc/api/frame_transformer_interface.h"
#include "third_party/webrtc/api/test/mock_transformable_audio_frame.h"

namespace blink {

namespace {

using ::testing::NiceMock;

class RTCEncodedAudioUnderlyingSourceTest : public testing::Test {
 public:
  RTCEncodedAudioUnderlyingSource* CreateSource(ScriptState* script_state) {
    return MakeGarbageCollected<RTCEncodedAudioUnderlyingSource>(
        script_state, CrossThreadBindOnce(disconnect_callback_.Get()));
  }

 protected:
  test::TaskEnvironment task_environment_;
  base::MockOnceClosure disconnect_callback_;
};

}  // namespace

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       SourceDataFlowsThroughStreamAndCloses) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* source = CreateSource(script_state);
  auto* stream =
      ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  NonThrowableExceptionState exception_state;
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, exception_state);

  ScriptPromiseTester read_tester(script_state,
                                  reader->read(script_state, exception_state));
  EXPECT_FALSE(read_tester.IsFulfilled());
  source->OnFrameFromSource(
      std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
  read_tester.WaitUntilSettled();
  EXPECT_TRUE(read_tester.IsFulfilled());

  EXPECT_CALL(disconnect_callback_, Run());
  source->Close();
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest, CancelStream) {
  V8TestingScope v8_scope;
  auto* source = CreateSource(v8_scope.GetScriptState());
  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      v8_scope.GetScriptState(), source, 0);

  EXPECT_CALL(disconnect_callback_, Run());
  NonThrowableExceptionState exception_state;
  stream->cancel(v8_scope.GetScriptState(), exception_state);
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       QueuedFramesAreDroppedWhenOverflow) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* source = CreateSource(script_state);
  // Create a stream, to ensure there is a controller associated to the source.
  ReadableStream::CreateWithCountQueueingStrategy(v8_scope.GetScriptState(),
                                                  source, 0);
  for (int i = 0; i > RTCEncodedAudioUnderlyingSource::kMinQueueDesiredSize;
       --i) {
    EXPECT_EQ(source->Controller()->DesiredSize(), i);
    source->OnFrameFromSource(
        std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
  }
  EXPECT_EQ(source->Controller()->DesiredSize(),
            RTCEncodedAudioUnderlyingSource::kMinQueueDesiredSize);

  source->OnFrameFromSource(
      std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
  EXPECT_EQ(source->Controller()->DesiredSize(),
            RTCEncodedAudioUnderlyingSource::kMinQueueDesiredSize);

  EXPECT_CALL(disconnect_callback_, Run());
  source->Close();
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest, AvoidsLeaseOnMainThread) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* source = CreateSource(script_state);
  ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  source->OnFrameFromSource(
      std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
  EXPECT_FALSE(source->GetRealmThreadTypeLeasedForTesting().has_value());
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       AvoidsLeaseOnMainThreadWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* source = CreateSource(script_state);
  ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  source->OnFrameFromSource(
      std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
  EXPECT_FALSE(source->GetRealmThreadTypeLeasedForTesting().has_value());
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest, LeasesOnWorker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* source = CreateSource(script_state);
  source->SetRealmIsBoostableContextForTesting(true);
  ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  source->OnFrameFromSource(
      std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
  ASSERT_EQ(source->GetRealmThreadTypeLeasedForTesting(),
            base::ThreadType::kAudioProcessing);
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       AvoidsLeaseOnWorkerWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* source = CreateSource(script_state);
  source->SetRealmIsBoostableContextForTesting(true);
  ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  source->OnFrameFromSource(
      std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
  EXPECT_FALSE(source->GetRealmThreadTypeLeasedForTesting().has_value());
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       ContextDestroyedCallsDisconnectCallback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebRtcUseMediaThreadTypes);
  Persistent<RTCEncodedAudioUnderlyingSource> source;
  {
    V8TestingScope v8_scope;
    ScriptState* script_state = v8_scope.GetScriptState();
    source = CreateSource(script_state);
    source->SetRealmIsBoostableContextForTesting(true);
    ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

    source->OnFrameFromSource(
        std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
    ASSERT_EQ(source->GetRealmThreadTypeLeasedForTesting(),
              base::ThreadType::kAudioProcessing);

    EXPECT_CALL(disconnect_callback_, Run());
  }
  EXPECT_FALSE(source->GetRealmThreadTypeLeasedForTesting().has_value());
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       TransferResetsDisconnectCallbackBeforeContextDestroyed) {
  EXPECT_CALL(disconnect_callback_, Run()).Times(0);
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* source = CreateSource(script_state);
  ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  source->OnSourceTransferStarted();
  task_environment_.RunUntilIdle();
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       ReceiverOptimizerAfterContextDestroyedDisconnectsAndReturnsNull) {
  V8TestingScope v8_scope;
  base::MockRepeatingCallback<void(RTCEncodedAudioUnderlyingSource*,
                                   scoped_refptr<base::SingleThreadTaskRunner>)>
      set_underlying_source;
  RtcEncodedAudioReceiverSourceOptimizer optimizer(
      CrossThreadBindRepeating(set_underlying_source.Get()),
      CrossThreadBindOnce(disconnect_callback_.Get()));

  v8_scope.GetExecutionContext()->NotifyContextDestroyed();

  EXPECT_CALL(set_underlying_source, Run(testing::_, testing::_)).Times(0);
  EXPECT_CALL(disconnect_callback_, Run()).Times(1);
  EXPECT_EQ(optimizer.PerformInProcessOptimization(v8_scope.GetScriptState()),
            nullptr);
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       SenderOptimizerAfterContextDestroyedDisconnectsAndReturnsNull) {
  V8TestingScope v8_scope;
  base::MockRepeatingCallback<void(RTCEncodedAudioUnderlyingSource*,
                                   scoped_refptr<base::SingleThreadTaskRunner>)>
      set_underlying_source;
  RtcEncodedAudioSenderSourceOptimizer optimizer(
      CrossThreadBindRepeating(set_underlying_source.Get()),
      CrossThreadBindOnce(disconnect_callback_.Get()));

  v8_scope.GetExecutionContext()->NotifyContextDestroyed();

  EXPECT_CALL(set_underlying_source, Run(testing::_, testing::_)).Times(0);
  EXPECT_CALL(disconnect_callback_, Run()).Times(1);
  EXPECT_EQ(optimizer.PerformInProcessOptimization(v8_scope.GetScriptState()),
            nullptr);
}

TEST_F(RTCEncodedAudioUnderlyingSourceTest,
       TransformerCallbackDropsFrameOnWrongThread) {
  auto background_runner = base::ThreadPool::CreateSingleThreadTaskRunner({});

  CrossThreadRepeatingFunction<void(
      std::unique_ptr<webrtc::TransformableAudioFrameInterface>)>
      callback;
  {
    V8TestingScope v8_scope;
    ScriptState* script_state = v8_scope.GetScriptState();
    auto* source = CreateSource(script_state);
    auto* stream = ReadableStream::CreateWithCountQueueingStrategy(script_state,
                                                                   source, 0);
    callback = source->CreateTransformerCallback();

    NonThrowableExceptionState exception_state;
    auto* reader =
        stream->GetDefaultReaderForTesting(script_state, exception_state);
    ScriptPromiseTester read_tester(
        script_state, reader->read(script_state, exception_state));

    // Invoking on a different thread must drop the frame without touching the
    // source (unwrapping the CrossThreadHandle on a non-creation thread would
    // hit a CHECK).
    base::RunLoop wrong_thread_loop;
    background_runner->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(
            [](decltype(callback)* cb) {
              cb->Run(std::make_unique<
                      NiceMock<webrtc::MockTransformableAudioFrame>>());
            },
            base::Unretained(&callback)),
        wrong_thread_loop.QuitClosure());
    wrong_thread_loop.Run();
    EXPECT_FALSE(read_tester.IsFulfilled());

    // Invoking on the creation thread delivers the frame normally.
    callback.Run(
        std::make_unique<NiceMock<webrtc::MockTransformableAudioFrame>>());
    read_tester.WaitUntilSettled();
    EXPECT_TRUE(read_tester.IsFulfilled());

    EXPECT_CALL(disconnect_callback_, Run());
  }

  // Invoking on a different thread after the context has been destroyed must
  // still safely drop the frame without dereferencing the source.
  base::RunLoop after_destroy_loop;
  background_runner->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(
          [](decltype(callback)* cb) {
            cb->Run(std::make_unique<
                    NiceMock<webrtc::MockTransformableAudioFrame>>());
          },
          base::Unretained(&callback)),
      after_destroy_loop.QuitClosure());
  after_destroy_loop.Run();
}

}  // namespace blink
