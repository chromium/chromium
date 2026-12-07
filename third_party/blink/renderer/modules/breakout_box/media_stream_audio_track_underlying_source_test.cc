// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/breakout_box/media_stream_audio_track_underlying_source.h"

#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_timestamp_helper.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/modules/mediastream/web_media_stream_track.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream_read_result.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller_with_script_scope.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance.h"
#include "third_party/blink/renderer/core/timing/time_clamper.h"
#include "third_party/blink/renderer/core/timing/worker_global_scope_performance.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/modules/breakout_box/breakout_box_util.h"
#include "third_party/blink/renderer/modules/breakout_box/pushable_media_stream_audio_source.h"
#include "third_party/blink/renderer/modules/breakout_box/stream_test_utils.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track_impl.h"
#include "third_party/blink/renderer/modules/mediastream/media_timestamp_clamper.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_audio_sink.h"
#include "third_party/blink/renderer/modules/webcodecs/audio_data.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component_impl.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/io_task_runner_testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"

using testing::_;
using testing::AnyNumber;

namespace blink {

namespace {
constexpr int kSampleRate = 8000;
constexpr int kFramesPerBuffer = 800;
constexpr int kNumFrames = 10;
const media::AudioParameters kMonoParams =
    media::AudioParameters(media::AudioParameters::AUDIO_PCM_LINEAR,
                           media::ChannelLayoutConfig::Mono(),
                           kSampleRate,
                           kFramesPerBuffer);

const media::AudioParameters kStereoParams =
    media::AudioParameters(media::AudioParameters::AUDIO_PCM_LINEAR,
                           media::ChannelLayoutConfig::Stereo(),
                           kSampleRate,
                           kFramesPerBuffer);
}  // namespace

class MediaStreamAudioTrackUnderlyingSourceTest : public testing::Test {
 public:
  void SetUp() override {
    feature_list_ = std::make_unique<base::test::ScopedFeatureList>();
    feature_list_->InitAndEnableFeature(
        kBreakoutBoxExposePageRelativeAudioCaptureTime);
  }

  ~MediaStreamAudioTrackUnderlyingSourceTest() override {
    platform_->RunUntilIdle();
    WebHeap::CollectAllGarbageForTesting();
  }

  MediaStreamTrack* CreateTrack(ExecutionContext* execution_context) {
    auto pushable_audio_source =
        std::make_unique<PushableMediaStreamAudioSource>(
            scheduler::GetSingleThreadTaskRunnerForTesting(),
            platform_->GetIOTaskRunner());
    PushableMediaStreamAudioSource* pushable_audio_source_ptr =
        pushable_audio_source.get();
    MediaStreamSource* media_stream_source =
        MakeGarbageCollected<MediaStreamSource>(
            "dummy_source_id", MediaStreamSource::kTypeAudio,
            "dummy_source_name", false /* remote */,
            std::move(pushable_audio_source));
    MediaStreamComponent* component =
        MakeGarbageCollected<MediaStreamComponentImpl>(
            "audio_track", media_stream_source,
            std::make_unique<MediaStreamAudioTrack>(true /* is_local_track */));
    pushable_audio_source_ptr->ConnectToInitializedTrack(component);

    return MakeGarbageCollected<MediaStreamTrackImpl>(execution_context,
                                                      component);
  }

  MediaStreamAudioTrackUnderlyingSource* CreateSource(ScriptState* script_state,
                                                      MediaStreamTrack* track,
                                                      wtf_size_t buffer_size) {
    return MakeGarbageCollected<MediaStreamAudioTrackUnderlyingSource>(
        script_state, track->Component(), nullptr, buffer_size);
  }

  MediaStreamAudioTrackUnderlyingSource* CreateSource(ScriptState* script_state,
                                                      MediaStreamTrack* track) {
    return CreateSource(script_state, track, 1u);
  }

 protected:
  // Pushes data into |track|. |timestamp| is the reference time at the
  // beginning of the audio data to be pushed into |track|.

  void SetChannelData(media::AudioBus* bus, int channel, float value) {
    ASSERT_LE(channel, bus->channels());
    std::ranges::fill(bus->channel(channel), value);
  }

  bool DataMatches(scoped_refptr<media::AudioBuffer> buffer,
                   const media::AudioBus& bus) {
    EXPECT_EQ(bus.channels(), buffer->channel_count());
    EXPECT_EQ(bus.frames(), buffer->frame_count());

    for (int ch = 0; ch < bus.channels(); ++ch) {
      if (bus.channel(ch) != buffer->planar_channel_cast<const float>(ch)) {
        return false;
      }
    }

    return true;
  }

  std::unique_ptr<media::AudioBus> CreateTestData(
      const media::AudioParameters params,
      float channel_value_increment) {
    auto audio_bus = media::AudioBus::Create(params);
    for (int ch = 0; ch < audio_bus->channels(); ++ch) {
      SetChannelData(audio_bus.get(), ch, (ch + 1) * channel_value_increment);
    }
    return audio_bus;
  }

  test::TaskEnvironment task_environment_;
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform_;
  std::unique_ptr<base::test::ScopedFeatureList> feature_list_;

  void PushData(
      MediaStreamTrack* track,
      const std::optional<base::TimeDelta>& timestamp = std::nullopt) {
    auto data = media::AudioBuffer::CreateEmptyBuffer(
        media::ChannelLayout::CHANNEL_LAYOUT_STEREO, /*channel_count=*/2,
        kSampleRate, kNumFrames, timestamp.value_or(base::Seconds(1)));
    PushableMediaStreamAudioSource* pushable_audio_source =
        static_cast<PushableMediaStreamAudioSource*>(
            MediaStreamAudioSource::From(track->Component()->Source()));
    pushable_audio_source->PushAudioData(std::move(data));
  }
};

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       AudioDataFlowsThroughStreamAndCloses) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(script_state, track);
  auto* stream =
      ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  NonThrowableExceptionState exception_state;
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, exception_state);

  ScriptPromiseTester read_tester(script_state,
                                  reader->read(script_state, exception_state));
  EXPECT_FALSE(read_tester.IsFulfilled());
  PushData(track);
  read_tester.WaitUntilSettled();
  EXPECT_TRUE(read_tester.IsFulfilled());

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       CancelStreamDisconnectsFromTrack) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(script_state, track);
  auto* stream =
      ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  // The stream is connected to a sink.
  EXPECT_TRUE(source->Track());

  NonThrowableExceptionState exception_state;
  stream->cancel(script_state, exception_state);

  // Canceling the stream disconnects it from the track.
  EXPECT_FALSE(source->Track());
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       DropOldFramesWhenQueueIsFull) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  const wtf_size_t buffer_size = 5;
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(script_state, track, buffer_size);
  EXPECT_EQ(source->MaxQueueSize(), buffer_size);
  auto* stream =
      ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  // Add a sink to the track to make it possible to wait until a pushed frame
  // is delivered to sinks, including |source|, which is a sink of the track.
  MockMediaStreamAudioSink mock_sink;
  WebMediaStreamAudioSink::AddToAudioTrack(
      &mock_sink, WebMediaStreamTrack(track->Component()));

  auto push_frame_sync = [&mock_sink, track,
                          this](const base::TimeDelta timestamp) {
    base::RunLoop sink_loop;
    EXPECT_CALL(mock_sink, OnData(_, _))
        .WillOnce(base::test::RunOnceClosure(sink_loop.QuitClosure()));
    PushData(track, timestamp);
    sink_loop.Run();
  };

  for (wtf_size_t i = 0; i < buffer_size; ++i) {
    base::TimeDelta timestamp = base::Seconds(i);
    push_frame_sync(timestamp);
  }

  // Push another frame while the queue is full.
  push_frame_sync(base::Seconds(buffer_size));

  // Since the queue was full, the oldest frame from the queue (timestamp 0)
  // should have been dropped.
  NonThrowableExceptionState exception_state;
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, exception_state);
  Performance* performance =
      GetPerformanceFromExecutionContext(v8_scope.GetExecutionContext());
  ASSERT_TRUE(performance);
  base::TimeTicks time_origin = performance->GetTimeOriginInternal();
  bool cross_origin_isolated = performance->CrossOriginIsolatedCapability();

  for (wtf_size_t i = 1; i <= buffer_size; ++i) {
    AudioData* audio_data = ReadObjectFromStream<AudioData>(v8_scope, reader);
    base::TimeDelta pushed_timestamp = base::Seconds(i);
    base::TimeTicks capture_time = base::TimeTicks() + pushed_timestamp;
    base::TimeDelta expected_timestamp = MediaMonotonicTimeToRelativeTimeDelta(
        time_origin, capture_time, cross_origin_isolated);
    EXPECT_EQ(audio_data->timestamp(), expected_timestamp.InMicroseconds());
  }

  // Pulling causes a pending pull since there are no frames available for
  // reading.
  EXPECT_EQ(source->NumPendingPullsForTesting(), 0);
  source->Pull(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(source->NumPendingPullsForTesting(), 1);

  source->Close();
  WebMediaStreamAudioSink::RemoveFromAudioTrack(
      &mock_sink, WebMediaStreamTrack(track->Component()));
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest, QueueSizeCannotBeZero) {
  V8TestingScope v8_scope;
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(v8_scope.GetScriptState(), track, 0u);
  // Queue size is always at least 1, even if 0 is requested.
  EXPECT_EQ(source->MaxQueueSize(), 1u);
  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest, PlatformSourceAliveAfterGC) {
  // This persistent is used to make |track->Component()| (and its
  // MediaStreamAudioTrack) outlive |v8_scope| and stay alive after GC.
  Persistent<MediaStreamComponent> component;
  {
    V8TestingScope v8_scope;
    auto* track = CreateTrack(v8_scope.GetExecutionContext());
    component = track->Component();
    auto* source = CreateSource(v8_scope.GetScriptState(), track);
    ReadableStream::CreateWithCountQueueingStrategy(v8_scope.GetScriptState(),
                                                    source, 0);
    // |source| is a sink of |track|.
    EXPECT_TRUE(source->Track());
  }
  blink::WebHeap::CollectAllGarbageForTesting();
  // At this point, if |source| were still a sink of the MediaStreamAudioTrack
  // owned by |component|, the MediaStreamAudioTrack cleanup would crash since
  // it would try to access |source|, which has been garbage collected.
  // A scenario like this one could occur when an execution context is detached.
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest, BufferPooling_Simple) {
  V8TestingScope v8_scope;
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(v8_scope.GetScriptState(), track, 0u);
  auto* buffer_pool = source->GetAudioBufferPoolForTesting();

  // Needs to be called before CopyIntoAudioBuffer().
  buffer_pool->SetFormat(kStereoParams);

  // Create fake data with distinct channels.
  auto audio_bus = CreateTestData(kStereoParams, 0.25);
  base::TimeTicks now = base::TimeTicks::Now();

  // Send data to the pool.
  auto buffer = buffer_pool->CopyIntoAudioBuffer(*audio_bus, now);

  // Verify returned data.
  EXPECT_TRUE(DataMatches(buffer, *audio_bus));

  // Verify that the timestamp is page-relative.
  Performance* performance =
      GetPerformanceFromExecutionContext(v8_scope.GetExecutionContext());
  ASSERT_TRUE(performance);
  base::TimeDelta expected_timestamp = MediaMonotonicTimeToRelativeTimeDelta(
      performance->GetTimeOriginInternal(), now,
      performance->CrossOriginIsolatedCapability());
  EXPECT_EQ(buffer->timestamp(), expected_timestamp);

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       BufferPooling_UsesPerformanceClamperWhenDedicatedClamperDisabled) {
  feature_list_ = std::make_unique<base::test::ScopedFeatureList>();
  feature_list_->InitWithFeatures(
      {kBreakoutBoxExposePageRelativeAudioCaptureTime},
      {kBreakoutBoxDedicatedMediaTimestampClamper});

  V8TestingScope v8_scope;
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(v8_scope.GetScriptState(), track, 0u);
  auto* buffer_pool = source->GetAudioBufferPoolForTesting();
  buffer_pool->SetFormat(kStereoParams);

  auto audio_bus = CreateTestData(kStereoParams, 0.25);
  base::TimeTicks now = base::TimeTicks::Now();
  auto buffer = buffer_pool->CopyIntoAudioBuffer(*audio_bus, now);

  // With the flag disabled, the original Performance-based timestamp is used.
  Performance* performance =
      GetPerformanceFromExecutionContext(v8_scope.GetExecutionContext());
  ASSERT_TRUE(performance);
  EXPECT_EQ(buffer->timestamp(),
            base::Milliseconds(Performance::MonotonicTimeToDOMHighResTimeStamp(
                performance->GetTimeOriginInternal(), now,
                /*allow_negative_value=*/true,
                performance->CrossOriginIsolatedCapability())));

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest, BufferPooling_BufferReuse) {
  V8TestingScope v8_scope;
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(v8_scope.GetScriptState(), track, 0u);
  auto* buffer_pool = source->GetAudioBufferPoolForTesting();

  // Needs to be called before CopyIntoAudioBuffer().
  buffer_pool->SetFormat(kStereoParams);

  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 0);

  // Create fake data with distinct channels.
  auto audio_bus = CreateTestData(kStereoParams, 0.25);
  auto other_audio_bus = CreateTestData(kStereoParams, 0.33);
  base::TimeTicks now = base::TimeTicks::Now();

  // Send data to the pool.
  auto buffer = buffer_pool->CopyIntoAudioBuffer(*audio_bus, now);

  // Verify returned data.
  EXPECT_TRUE(DataMatches(buffer, *audio_bus));

  // We should have allocated a single buffer.
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 1);

  // Release all references to `buffer`. The pool should still keep one.
  buffer.reset();
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 1);

  // Request a new buffer.
  auto other_buffer = buffer_pool->CopyIntoAudioBuffer(*other_audio_bus, now);

  // There should be no extra allocation since `buffer` was cleared.
  EXPECT_TRUE(DataMatches(other_buffer, *other_audio_bus));
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 1);

  // Request another buffer, without releasing `other_buffer`.
  buffer = buffer_pool->CopyIntoAudioBuffer(*audio_bus, now);

  // There should be two allocated buffers now.
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 2);

  // Make sure we didn't overwrite any data.
  EXPECT_TRUE(DataMatches(buffer, *audio_bus));
  EXPECT_TRUE(DataMatches(other_buffer, *other_audio_bus));

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest, BufferPooling_FormatChange) {
  V8TestingScope v8_scope;
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(v8_scope.GetScriptState(), track, 0u);
  auto* buffer_pool = source->GetAudioBufferPoolForTesting();

  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 0);

  // Needs to be called before CopyIntoAudioBuffer().
  buffer_pool->SetFormat(kStereoParams);

  // Create fake data with distinct channels.
  auto stereo_audio_bus = CreateTestData(kStereoParams, 0.25);
  auto mono_audio_bus = CreateTestData(kMonoParams, 0.33);
  base::TimeTicks now = base::TimeTicks::Now();

  // Send data to the pool.
  auto buffer_a = buffer_pool->CopyIntoAudioBuffer(*stereo_audio_bus, now);
  auto buffer_b = buffer_pool->CopyIntoAudioBuffer(*stereo_audio_bus, now);

  // We should have allocated 2 buffers.
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 2);

  // Sending an identical formats should not clear the pool.
  buffer_pool->SetFormat(kStereoParams);
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 2);

  // Sending a different format should clear the pool.
  buffer_pool->SetFormat(kMonoParams);
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 0);

  // Make sure the references we are holding are still valid.
  EXPECT_TRUE(DataMatches(buffer_a, *stereo_audio_bus));
  EXPECT_TRUE(DataMatches(buffer_b, *stereo_audio_bus));

  // Send data in the new format to the pool.
  auto mono_buffer = buffer_pool->CopyIntoAudioBuffer(*mono_audio_bus, now);

  // The pool should allocate new buffers.
  EXPECT_EQ(buffer_pool->GetSizeForTesting(), 1);

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       LeaseOnMainThreadFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope scope;
  auto* track = CreateTrack(scope.GetExecutionContext());
  auto* source = CreateSource(scope.GetScriptState(), track);

  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      scope.GetScriptState(), source, 0);
  NonThrowableExceptionState exception_state;
  auto* reader = stream->GetDefaultReaderForTesting(scope.GetScriptState(),
                                                    exception_state);
  ScriptPromiseTester tester(
      scope.GetScriptState(),
      reader->read(scope.GetScriptState(), exception_state));
  PushData(track);
  tester.WaitUntilSettled();
  EXPECT_FALSE(source->GetRealmThreadTypeLeasedForTesting().has_value());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       LeaseOnMainThreadFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope scope;
  auto* track = CreateTrack(scope.GetExecutionContext());
  auto* source = CreateSource(scope.GetScriptState(), track);

  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      scope.GetScriptState(), source, 0);
  NonThrowableExceptionState exception_state;
  auto* reader = stream->GetDefaultReaderForTesting(scope.GetScriptState(),
                                                    exception_state);
  ScriptPromiseTester tester(
      scope.GetScriptState(),
      reader->read(scope.GetScriptState(), exception_state));
  PushData(track);
  tester.WaitUntilSettled();
  EXPECT_FALSE(source->GetRealmThreadTypeLeasedForTesting().has_value());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       LeaseOnWorkerFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope scope;
  auto* track = CreateTrack(scope.GetExecutionContext());
  auto* source = CreateSource(scope.GetScriptState(), track);
  source->SetRealmIsBoostableContextForTesting(true);

  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      scope.GetScriptState(), source, 0);
  NonThrowableExceptionState exception_state;
  auto* reader = stream->GetDefaultReaderForTesting(scope.GetScriptState(),
                                                    exception_state);
  ScriptPromiseTester tester(
      scope.GetScriptState(),
      reader->read(scope.GetScriptState(), exception_state));
  PushData(track);
  tester.WaitUntilSettled();
  EXPECT_FALSE(source->GetRealmThreadTypeLeasedForTesting().has_value());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest, LeaseOnWorkerFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebRtcUseMediaThreadTypes);
  V8TestingScope scope;
  auto* track = CreateTrack(scope.GetExecutionContext());
  auto* source = CreateSource(scope.GetScriptState(), track);
  source->SetRealmIsBoostableContextForTesting(true);

  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      scope.GetScriptState(), source, 0);
  NonThrowableExceptionState exception_state;
  auto* reader = stream->GetDefaultReaderForTesting(scope.GetScriptState(),
                                                    exception_state);

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      reader->read(scope.GetScriptState(), exception_state));
  PushData(track);
  tester.WaitUntilSettled();
  EXPECT_EQ(source->GetRealmThreadTypeLeasedForTesting(),
            base::ThreadType::kAudioProcessing);
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       AudioDataTimestampIsPageRelativeCaptureTime) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();
  auto* track = CreateTrack(v8_scope.GetExecutionContext());
  auto* source = CreateSource(script_state, track);
  auto* stream =
      ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  NonThrowableExceptionState exception_state;
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, exception_state);

  // Setup format.
  source->OnSetFormat(kStereoParams);

  // Create fake data.
  auto audio_bus = CreateTestData(kStereoParams, 0.25);
  base::TimeTicks capture_time1 = base::TimeTicks::Now();

  // Call OnData directly to simulate frame delivery.
  source->OnData(*audio_bus, capture_time1);

  // Read first frame.
  AudioData* audio_data1 = ReadObjectFromStream<AudioData>(v8_scope, reader);
  ASSERT_TRUE(audio_data1);

  // Verify that timestamp is page-relative capture time in microseconds.
  Performance* performance =
      GetPerformanceFromExecutionContext(v8_scope.GetExecutionContext());
  ASSERT_TRUE(performance);
  base::TimeDelta expected_capture_time1 =
      MediaMonotonicTimeToRelativeTimeDelta(
          performance->GetTimeOriginInternal(), capture_time1,
          performance->CrossOriginIsolatedCapability());
  EXPECT_EQ(audio_data1->timestamp(), expected_capture_time1.InMicroseconds());

  // Deliver second frame after some delay.
  base::TimeDelta delay = base::Milliseconds(100);
  base::TimeTicks capture_time2 = capture_time1 + delay;
  source->OnData(*audio_bus, capture_time2);

  // Read second frame.
  AudioData* audio_data2 = ReadObjectFromStream<AudioData>(v8_scope, reader);
  ASSERT_TRUE(audio_data2);

  base::TimeDelta expected_capture_time2 =
      MediaMonotonicTimeToRelativeTimeDelta(
          performance->GetTimeOriginInternal(), capture_time2,
          performance->CrossOriginIsolatedCapability());
  EXPECT_EQ(audio_data2->timestamp(), expected_capture_time2.InMicroseconds());

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       AudioDataTimestampIsNotRelativeToPageOriginWhenFeatureDisabled) {
  feature_list_ = std::make_unique<base::test::ScopedFeatureList>();
  feature_list_->InitAndDisableFeature(
      kBreakoutBoxExposePageRelativeAudioCaptureTime);

  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* track = CreateTrack(scope.GetExecutionContext());
  auto* source = CreateSource(script_state, track);
  auto* stream =
      ReadableStream::CreateWithCountQueueingStrategy(script_state, source, 0);

  NonThrowableExceptionState exception_state;
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, exception_state);

  // Setup format.
  source->OnSetFormat(kStereoParams);

  // Create fake data.
  auto audio_bus = CreateTestData(kStereoParams, 0.25);
  base::TimeTicks capture_time = base::TimeTicks::Now();

  // Call OnData directly to simulate frame delivery.
  source->OnData(*audio_bus, capture_time);

  // Read frame.
  AudioData* audio_data = ReadObjectFromStream<AudioData>(scope, reader);
  ASSERT_TRUE(audio_data);

  // Verify that the timestamp is not page-relative with the flag disabled.
  int64_t expected_timestamp_us =
      (capture_time - base::TimeTicks()).InMicroseconds();
  EXPECT_EQ(audio_data->timestamp(), expected_timestamp_us);

  source->Close();
  track->stopTrack(scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       UpdateRealmInfoUpdatesAudioTimestamp) {
  V8TestingScope v8_scope;
  MediaStreamTrack* track = CreateTrack(v8_scope.GetExecutionContext());
  MediaStreamAudioTrackUnderlyingSource* source =
      CreateSource(v8_scope.GetScriptState(), track, 0u);
  MediaStreamAudioTrackUnderlyingSource::AudioBufferPool* buffer_pool =
      source->GetAudioBufferPoolForTesting();

  buffer_pool->SetFormat(kStereoParams);
  std::unique_ptr<media::AudioBus> audio_bus =
      CreateTestData(kStereoParams, 0.25);
  base::TimeTicks capture_time = base::TimeTicks::Now();

  Performance* performance =
      GetPerformanceFromExecutionContext(v8_scope.GetExecutionContext());
  ASSERT_TRUE(performance);
  base::TimeTicks initial_time_origin = performance->GetTimeOriginInternal();
  bool initial_cross_origin_isolated =
      performance->CrossOriginIsolatedCapability();

  scoped_refptr<media::AudioBuffer> buffer_initial =
      buffer_pool->CopyIntoAudioBuffer(*audio_bus, capture_time);
  base::TimeDelta expected_initial_timestamp =
      MediaMonotonicTimeToRelativeTimeDelta(initial_time_origin, capture_time,
                                            initial_cross_origin_isolated);
  EXPECT_EQ(buffer_initial->timestamp(), expected_initial_timestamp);

  base::TimeTicks new_time_origin = initial_time_origin - base::Seconds(1);
  source->UpdateRealmInfo(new_time_origin, /*is_cross_origin_isolated=*/true);

  scoped_refptr<media::AudioBuffer> buffer_updated =
      buffer_pool->CopyIntoAudioBuffer(*audio_bus, capture_time);
  base::TimeDelta expected_updated_timestamp =
      MediaMonotonicTimeToRelativeTimeDelta(
          new_time_origin, capture_time,
          /*cross_origin_isolated_capability=*/true);
  EXPECT_EQ(buffer_updated->timestamp(), expected_updated_timestamp);
  EXPECT_NE(buffer_initial->timestamp(), buffer_updated->timestamp());

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

TEST_F(MediaStreamAudioTrackUnderlyingSourceTest,
       AudioDataTimestampUsesDedicatedMediaClamper) {
  V8TestingScope v8_scope;
  Performance* performance =
      GetPerformanceFromExecutionContext(v8_scope.GetExecutionContext());
  ASSERT_TRUE(performance);
  const base::TimeTicks time_origin = performance->GetTimeOriginInternal();
  MediaStreamTrack* track = CreateTrack(v8_scope.GetExecutionContext());
  MediaStreamAudioTrackUnderlyingSource* source =
      CreateSource(v8_scope.GetScriptState(), track, 0u);
  auto* pool = source->GetAudioBufferPoolForTesting();
  pool->SetFormat(kStereoParams);
  auto audio_bus = CreateTestData(kStereoParams, 0.25);

  EXPECT_EQ(
      pool->CopyIntoAudioBuffer(*audio_bus, base::TimeTicks())->timestamp(),
      base::TimeDelta());
  constexpr base::TimeDelta kResolution =
      base::Microseconds(TimeClamper::kCoarseResolutionMicroseconds);
  int diffs_from_performance = 0;
  for (int i = 0; i < 64; ++i) {
    const base::TimeTicks t = base::TimeTicks() + base::Seconds(10) +
                              i * kResolution + kResolution / 2;
    const base::TimeDelta ts =
        pool->CopyIntoAudioBuffer(*audio_bus, t)->timestamp();
    EXPECT_EQ(ts,
              MediaMonotonicTimeToRelativeTimeDelta(
                  time_origin, t, /*cross_origin_isolated_capability=*/false));
    if (ts !=
        ClampPerformanceTimeResolutionAsTimeDelta(
            t.since_origin(), /*cross_origin_isolated_capability=*/false) -
            ClampPerformanceTimeResolutionAsTimeDelta(
                time_origin.since_origin(),
                /*cross_origin_isolated_capability=*/false)) {
      ++diffs_from_performance;
    }
  }
  EXPECT_GT(diffs_from_performance, 0);

  source->Close();
  track->stopTrack(v8_scope.GetExecutionContext());
}

}  // namespace blink
