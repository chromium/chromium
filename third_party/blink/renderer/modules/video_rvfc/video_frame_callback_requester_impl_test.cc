// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/video_rvfc/video_frame_callback_requester_impl.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/dom/scripted_animation_controller.h"
#include "third_party/blink/renderer/core/html/media/html_media_test_helper.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/timing/performance.h"
#include "third_party/blink/renderer/modules/mediastream/media_timestamp_clamper.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"
#include "third_party/blink/renderer/platform/testing/empty_web_media_player.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

using testing::_;
using testing::ByMove;
using testing::Return;

namespace blink {

using VideoFramePresentationMetadata =
    WebMediaPlayer::VideoFramePresentationMetadata;

namespace {

// Not a multiple of the 100us or 5us clamping resolutions, so tests can
// tell whether `mediaTime` was clamped.
constexpr base::TimeDelta kMediaTime = base::Microseconds(3'141'593);

constexpr int kNumBuckets = 64;

// Returns a value in the middle of the `bucket`-th clamping bucket after 10 s.
base::TimeDelta MidBucketOffset(int bucket) {
  static constexpr base::TimeDelta kResolution =
      base::Microseconds(TimeClamper::kCoarseResolutionMicroseconds);
  return base::Seconds(10) + bucket * kResolution + kResolution / 2;
}

class MockWebMediaPlayer : public EmptyWebMediaPlayer {
 public:
  MOCK_METHOD0(UpdateFrameIfStale, void());
  MOCK_METHOD0(RequestVideoFrameCallback, void());
  MOCK_METHOD0(GetVideoFramePresentationMetadata,
               std::unique_ptr<VideoFramePresentationMetadata>());
};

class MockFunction : public ScriptFunction {
 public:
  MockFunction() = default;

  MOCK_METHOD2(Call, ScriptValue(ScriptState*, ScriptValue));
};

// Helper class to wrap a VideoFramePresentationData, which can't have a copy
// constructor, due to it having a media::VideoFrameMetadata instance.
class MetadataHelper {
 public:
  static const VideoFramePresentationMetadata& GetDefaultMedatada() {
    return metadata_;
  }

  static std::unique_ptr<VideoFramePresentationMetadata> CopyDefaultMedatada() {
    auto copy = std::make_unique<VideoFramePresentationMetadata>();

    copy->presented_frames = metadata_.presented_frames;
    copy->presentation_time = metadata_.presentation_time;
    copy->expected_display_time = metadata_.expected_display_time;
    copy->width = metadata_.width;
    copy->height = metadata_.height;
    copy->media_time = metadata_.media_time;
    copy->metadata.MergeMetadataFrom(metadata_.metadata);

    return copy;
  }

  // This method should be called by each test, passing in its own
  // DocumentLoadTiming::ReferenceMonotonicTime(). Otherwise, we will run into
  // clamping verification test issues, as described below.
  static void ReinitializeFields(base::TimeTicks now) {
    // We don't want any time ticks be a multiple of 5us, otherwise, we couldn't
    // tell whether or not the implementation clamped their values. Therefore,
    // we manually set the values for a deterministic test, and make sure we
    // have sub-microsecond resolution for those values.

    metadata_.presented_frames = 42;
    metadata_.presentation_time = now + base::Milliseconds(10.1234);
    metadata_.expected_display_time = now + base::Milliseconds(26.3467);
    metadata_.width = 320;
    metadata_.height = 480;
    metadata_.media_time = kMediaTime;
    metadata_.metadata.processing_time = base::Milliseconds(60.982);
    metadata_.metadata.capture_begin_time = now + base::Milliseconds(5.6785);
    metadata_.metadata.receive_time = now + base::Milliseconds(17.1234);
    metadata_.metadata.rtp_timestamp = 12345;
  }

 private:
  static VideoFramePresentationMetadata metadata_;
};

VideoFramePresentationMetadata MetadataHelper::metadata_;

// Helper class that compares the parameters used when invoking a callback, with
// the reference parameters we expect.
class VfcRequesterParameterVerifierCallback
    : public VideoFrameRequestCallbackCollection::VideoFrameCallback {
 public:
  explicit VfcRequesterParameterVerifierCallback(DocumentLoader* loader)
      : loader_(loader) {}
  ~VfcRequesterParameterVerifierCallback() override = default;

  void Invoke(double now, const VideoFrameCallbackMetadata* metadata) override {
    was_invoked_ = true;
    now_ = now;

    auto expected = MetadataHelper::GetDefaultMedatada();
    EXPECT_EQ(expected.presented_frames, metadata->presentedFrames());
    EXPECT_EQ((unsigned int)expected.width, metadata->width());
    EXPECT_EQ((unsigned int)expected.height, metadata->height());
    EXPECT_EQ(expected.media_time.InSecondsF(), metadata->mediaTime());

    EXPECT_EQ(*expected.metadata.rtp_timestamp, metadata->rtpTimestamp());

    // Verify that values were correctly clamped.
    VerifyTicksClamping(expected.presentation_time,
                        metadata->presentationTime(), "presentation_time");
    VerifyTicksClamping(expected.expected_display_time,
                        metadata->expectedDisplayTime(),
                        "expected_display_time");

    if (base::FeatureList::IsEnabled(
            kVideoFrameCallbackDedicatedMediaTimestampClamper)) {
      EXPECT_EQ(MediaMonotonicTimeToRelativeTimeDelta(
                    loader_->GetTiming().ReferenceMonotonicTime(),
                    *expected.metadata.capture_begin_time,
                    /*cross_origin_isolated_capability=*/false)
                    .InMillisecondsF(),
                metadata->captureTime());
    } else {
      VerifyTicksClamping(*expected.metadata.capture_begin_time,
                          metadata->captureTime(), "capture_time");
    }

    VerifyTicksClamping(*expected.metadata.receive_time,
                        metadata->receiveTime(), "receive_time");

    base::TimeDelta processing_time = *expected.metadata.processing_time;
    EXPECT_EQ(ClampElapsedProcessingTime(processing_time),
              metadata->processingDuration());
    EXPECT_NE(processing_time.InSecondsF(), metadata->processingDuration());
  }

  double last_now() const { return now_; }
  bool was_invoked() const { return was_invoked_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(loader_);
    VideoFrameRequestCallbackCollection::VideoFrameCallback::Trace(visitor);
  }

 private:
  void VerifyTicksClamping(base::TimeTicks reference,
                           double actual,
                           std::string name) {
    EXPECT_EQ(TicksToClampedMillisecondsF(reference), actual)
        << name << " was not clamped properly.";
    EXPECT_NE(TicksToMillisecondsF(reference), actual)
        << "Did not successfully test clamping for " << name;
  }

  double TicksToClampedMillisecondsF(base::TimeTicks ticks) {
    return Performance::ClampTimeResolution(
        loader_->GetTiming().MonotonicTimeToZeroBasedDocumentTime(ticks),
        /*cross_origin_isolated_capability_=*/false);
  }

  double TicksToMillisecondsF(base::TimeTicks ticks) {
    return loader_->GetTiming()
        .MonotonicTimeToZeroBasedDocumentTime(ticks)
        .InMillisecondsF();
  }

  static double ClampElapsedProcessingTime(base::TimeDelta time) {
    return time.FloorToMultiple(base::Microseconds(100)).InSecondsF();
  }

  double now_;
  bool was_invoked_ = false;
  const Member<DocumentLoader> loader_;
};

class MetadataCapturingCallback final
    : public VideoFrameRequestCallbackCollection::VideoFrameCallback {
 public:
  void Invoke(double /*now*/,
              const VideoFrameCallbackMetadata* metadata) override {
    media_time_seconds_ = metadata->mediaTime();
    capture_time_ms_ = metadata->captureTime();
  }

  double MediaTimeSeconds() const { return media_time_seconds_; }
  double CaptureTimeMs() const { return capture_time_ms_; }

 private:
  double media_time_seconds_ = 0;
  double capture_time_ms_ = 0;
};

}  // namespace

class VideoFrameCallbackRequesterImplTest : public PageTestBase {
 public:
  virtual void SetUpWebMediaPlayer() {
    auto mock_media_player = std::make_unique<MockWebMediaPlayer>();
    media_player_ = mock_media_player.get();
    SetupPageWithClients(nullptr,
                         MakeGarbageCollected<test::MediaStubLocalFrameClient>(
                             std::move(mock_media_player)),
                         nullptr);
  }

  void SetUp() override {
    SetUpWebMediaPlayer();

    video_ = MakeGarbageCollected<HTMLVideoElement>(GetDocument());
    GetDocument().body()->appendChild(video_);

    LoadVideoSource();
    test::RunPendingTasks();
    UpdateAllLifecyclePhasesForTest();
  }

  virtual void LoadVideoSource() {
    video()->SetSrc(AtomicString("http://example.com/foo.mp4"));
  }

  static double GetClampedTimeInSeconds(base::TimeDelta time,
                                        bool cross_origin_isolated_capability) {
    return VideoFrameCallbackRequesterImpl::GetClampedTimeInSeconds(
        time, cross_origin_isolated_capability);
  }

  HTMLVideoElement* video() { return video_.Get(); }

  MockWebMediaPlayer* media_player() { return media_player_; }

  VideoFrameCallbackRequesterImpl& vfc_requester() {
    return VideoFrameCallbackRequesterImpl::From(*video());
  }

  void SimulateFramePresented() { video_->OnRequestVideoFrameCallback(); }

  void SimulateVideoFrameCallback(base::TimeTicks now) {
    PageAnimator::ServiceScriptedAnimations(
        now, {{GetDocument().GetScriptedAnimationController(), false}});
  }

  V8VideoFrameRequestCallback* GetCallback(ScriptState* script_state,
                                           MockFunction* function) {
    return V8VideoFrameRequestCallback::Create(
        function->ToV8Function(script_state));
  }

  // Creates minimal frame presentation metadata with `presented_frames`.
  static std::unique_ptr<VideoFramePresentationMetadata>
  MakePresentationMetadata(uint32_t presented_frames) {
    auto metadata = std::make_unique<VideoFramePresentationMetadata>();
    metadata->presented_frames = presented_frames;
    return metadata;
  }

  void RegisterCallbackDirectly(
      VideoFrameRequestCallbackCollection::VideoFrameCallback* callback) {
    vfc_requester().RegisterCallbackForTest(callback);
  }

 private:
  Persistent<HTMLVideoElement> video_;

  // Owned by HTMLVideoElementFrameClient.
  raw_ptr<MockWebMediaPlayer, DanglingUntriaged> media_player_;
};

class VideoFrameCallbackRequesterImplNullMediaPlayerTest
    : public VideoFrameCallbackRequesterImplTest {
 public:
  void SetUpWebMediaPlayer() override {
    SetupPageWithClients(nullptr,
                         MakeGarbageCollected<test::MediaStubLocalFrameClient>(
                             std::unique_ptr<MockWebMediaPlayer>(),
                             /* allow_empty_client */ true),
                         nullptr);
  }
};

class VideoFrameCallbackRequesterImplMediaStreamTest
    : public VideoFrameCallbackRequesterImplTest {
 public:
  void LoadVideoSource() final {
    MediaStreamComponentVector empty_components;
    video()->SetSrcObjectVariant(MakeGarbageCollected<MediaStreamDescriptor>(
        empty_components, empty_components));
  }

  // Runs the callbacks once for a new frame with `media_time` and
  // `capture_begin_time`, and returns the `mediaTime` and `captureTime` they
  // received.
  MetadataCapturingCallback* RunCallbacks(base::TimeDelta media_time,
                                          base::TimeTicks capture_begin_time) {
    EXPECT_EQ(video()->GetLoadType(), WebMediaPlayer::kLoadTypeMediaStream);
    MetadataHelper::ReinitializeFields(Timing().ReferenceMonotonicTime());
    std::unique_ptr<VideoFramePresentationMetadata> metadata =
        MetadataHelper::CopyDefaultMedatada();
    // Frames with an already presented frame count are skipped.
    metadata->presented_frames = ++presented_frames_;
    metadata->media_time = media_time;
    metadata->metadata.capture_begin_time = capture_begin_time;
    auto* callback = MakeGarbageCollected<MetadataCapturingCallback>();
    RegisterCallbackDirectly(callback);
    EXPECT_CALL(*media_player(), GetVideoFramePresentationMetadata())
        .WillOnce(Return(ByMove(std::move(metadata))));
    vfc_requester().OnExecution(10.0);
    testing::Mock::VerifyAndClear(media_player());
    return callback;
  }

  DocumentLoadTiming& Timing() { return GetDocument().Loader()->GetTiming(); }

 private:
  uint32_t presented_frames_ = 0;
};

TEST_F(VideoFrameCallbackRequesterImplTest, VerifyRequestVideoFrameCallback) {
  V8TestingScope scope;

  auto* function = MakeGarbageCollected<MockFunction>();

  // Queuing up a video.rVFC call should propagate to the WebMediaPlayer.
  EXPECT_CALL(*media_player(), RequestVideoFrameCallback()).Times(1);
  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), function));

  testing::Mock::VerifyAndClear(media_player());

  // Callbacks should not be run immediately when a frame is presented.
  EXPECT_CALL(*function, Call(_, _)).Times(0);
  SimulateFramePresented();

  testing::Mock::VerifyAndClear(function);

  // Callbacks should be called during the rendering steps.
  auto metadata = std::make_unique<VideoFramePresentationMetadata>();
  metadata->presented_frames = 1;

  EXPECT_CALL(*function, Call(_, _)).Times(1);
  EXPECT_CALL(*media_player(), GetVideoFramePresentationMetadata())
      .WillOnce(Return(ByMove(std::move(metadata))));
  SimulateVideoFrameCallback(base::TimeTicks::Now());

  testing::Mock::VerifyAndClear(function);
}

TEST_F(VideoFrameCallbackRequesterImplTest,
       VerifyCancelVideoFrameCallback_BeforePresentedFrame) {
  V8TestingScope scope;

  auto* function = MakeGarbageCollected<MockFunction>();

  // Queue and cancel a request before a frame is presented.
  int callback_id = vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), function));
  vfc_requester().cancelVideoFrameCallback(callback_id);

  EXPECT_CALL(*function, Call(_, _)).Times(0);
  SimulateFramePresented();
  SimulateVideoFrameCallback(base::TimeTicks::Now());

  testing::Mock::VerifyAndClear(function);
}

TEST_F(VideoFrameCallbackRequesterImplTest,
       VerifyCancelVideoFrameCallback_AfterPresentedFrame) {
  V8TestingScope scope;

  auto* function = MakeGarbageCollected<MockFunction>();

  // Queue a request.
  int callback_id = vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), function));
  SimulateFramePresented();

  // The callback should be scheduled for execution, but not yet run.
  EXPECT_CALL(*function, Call(_, _)).Times(0);
  vfc_requester().cancelVideoFrameCallback(callback_id);
  SimulateVideoFrameCallback(base::TimeTicks::Now());

  testing::Mock::VerifyAndClear(function);
}

TEST_F(VideoFrameCallbackRequesterImplTest,
       VerifyClearedMediaPlayerCancelsPendingExecution) {
  V8TestingScope scope;

  auto* function = MakeGarbageCollected<MockFunction>();

  // Queue a request.
  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), function));
  SimulateFramePresented();

  // The callback should be scheduled for execution, but not yet run.
  EXPECT_CALL(*function, Call(_, _)).Times(0);

  // Simulate the HTMLVideoElement getting changing its WebMediaPlayer.
  vfc_requester().OnWebMediaPlayerCleared();

  // This should be a no-op, else we could get metadata for a null frame.
  SimulateVideoFrameCallback(base::TimeTicks::Now());

  testing::Mock::VerifyAndClear(function);
}

TEST_F(VideoFrameCallbackRequesterImplTest, VerifyParameters_WindowRaf) {
  DocumentLoader* loader = GetDocument().Loader();
  DocumentLoadTiming& timing = loader->GetTiming();
  MetadataHelper::ReinitializeFields(timing.ReferenceMonotonicTime());

  auto* callback =
      MakeGarbageCollected<VfcRequesterParameterVerifierCallback>(loader);

  // Register the non-V8 callback.
  RegisterCallbackDirectly(callback);

  EXPECT_CALL(*media_player(), GetVideoFramePresentationMetadata())
      .WillOnce(Return(ByMove(MetadataHelper::CopyDefaultMedatada())));

  const double now_ms =
      timing.MonotonicTimeToZeroBasedDocumentTime(base::TimeTicks::Now())
          .InMillisecondsF();

  // Run the callbacks directly, since they weren't scheduled to be run by the
  // ScriptedAnimationController.
  vfc_requester().OnExecution(now_ms);

  EXPECT_EQ(callback->last_now(), now_ms);
  EXPECT_TRUE(callback->was_invoked());

  testing::Mock::VerifyAndClear(media_player());
}

// Makes sure `GetClampedTimeInSeconds()` clamps to 5us or 100us without float
// noise.
TEST_F(VideoFrameCallbackRequesterImplTest, ClampedTimeInSecondsResolution) {
  auto verify_resolution = [](bool cross_origin_isolated_capability,
                              int64_t resolution_us) {
    const double clamped_s =
        GetClampedTimeInSeconds(kMediaTime, cross_origin_isolated_capability);
    const int64_t exposed_us =
        std::llround(clamped_s * base::Time::kMicrosecondsPerSecond);
    EXPECT_EQ(exposed_us % resolution_us, 0);
    EXPECT_NE(exposed_us, kMediaTime.InMicroseconds());
    EXPECT_LE(std::abs(exposed_us - kMediaTime.InMicroseconds()),
              resolution_us);
    EXPECT_EQ(clamped_s, base::Microseconds(exposed_us).InSecondsF());
  };

  verify_resolution(/*cross_origin_isolated_capability=*/false,
                    TimeClamper::kCoarseResolutionMicroseconds);
  verify_resolution(/*cross_origin_isolated_capability=*/true,
                    TimeClamper::kFineResolutionMicroseconds);
}

TEST_F(VideoFrameCallbackRequesterImplMediaStreamTest,
       MediaStreamTimestampsUseDedicatedMediaClamper) {
  const base::TimeTicks reference_time = Timing().ReferenceMonotonicTime();

  // Checks that the dedicated media clamper is used instead of Performance's.
  // Each TimeClamper derives a pseudorandom rounding threshold per 100 us
  // bucket from its own secret, so for a value in the middle of a bucket two
  // clampers round in opposite directions with probability 1/2. With
  // Performance's clamper, all 64 buckets below would match. With the
  // dedicated clamper, they all match only with probability 2^-64.
  int diff_count = 0;
  for (int bucket = 0; bucket < kNumBuckets; ++bucket) {
    const base::TimeDelta offset = MidBucketOffset(bucket);
    const base::TimeTicks capture_begin_time = reference_time + offset;
    MetadataCapturingCallback* callback =
        RunCallbacks(offset, capture_begin_time);
    EXPECT_EQ(callback->MediaTimeSeconds(),
              ClampMediaTimeResolutionAsTimeDelta(
                  offset, /*cross_origin_isolated_capability=*/false)
                  .InSecondsF());
    EXPECT_EQ(callback->CaptureTimeMs(),
              MediaMonotonicTimeToRelativeTimeDelta(
                  reference_time, capture_begin_time,
                  /*cross_origin_isolated_capability=*/false)
                  .InMillisecondsF());
    if (callback->MediaTimeSeconds() !=
        GetClampedTimeInSeconds(offset,
                                /*cross_origin_isolated_capability=*/false)) {
      ++diff_count;
    }
  }
  EXPECT_GT(diff_count, 0);
}

TEST_F(VideoFrameCallbackRequesterImplMediaStreamTest,
       MediaStreamTimestampsUsePerformanceClamperWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kVideoFrameCallbackDedicatedMediaTimestampClamper);
  const base::TimeTicks reference_time = Timing().ReferenceMonotonicTime();

  for (int bucket = 0; bucket < kNumBuckets; ++bucket) {
    const base::TimeDelta offset = MidBucketOffset(bucket);
    MetadataCapturingCallback* callback =
        RunCallbacks(offset, reference_time + offset);
    EXPECT_EQ(callback->MediaTimeSeconds(),
              GetClampedTimeInSeconds(
                  offset, /*cross_origin_isolated_capability=*/false));
    EXPECT_EQ(callback->CaptureTimeMs(),
              Performance::ClampTimeResolution(
                  offset, /*cross_origin_isolated_capability=*/false));
  }
}

TEST_F(VideoFrameCallbackRequesterImplTest, OnXrFrameData) {
  V8TestingScope scope;

  // New immersive frames should not drive frame updates if we don't have any
  // pending callbacks.
  EXPECT_CALL(*media_player(), UpdateFrameIfStale()).Times(0);

  vfc_requester().OnImmersiveFrame();

  testing::Mock::VerifyAndClear(media_player());

  auto* function = MakeGarbageCollected<MockFunction>();
  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), function));

  // Immersive frames should trigger video frame updates when there are pending
  // callbacks.
  EXPECT_CALL(*media_player(), UpdateFrameIfStale());

  vfc_requester().OnImmersiveFrame();

  testing::Mock::VerifyAndClear(media_player());
}

TEST_F(VideoFrameCallbackRequesterImplTest,
       ReentrantOnExecutionDefersUntilNextFrame) {
  V8TestingScope scope;
  Vector<int> order;
  const base::TimeTicks now = base::TimeTicks::Now();

  auto* fn1 = MakeGarbageCollected<MockFunction>();
  auto* fn2 = MakeGarbageCollected<MockFunction>();
  auto* fn3 = MakeGarbageCollected<MockFunction>();

  EXPECT_CALL(*media_player(), RequestVideoFrameCallback()).Times(3);
  EXPECT_CALL(*media_player(), GetVideoFramePresentationMetadata())
      .WillOnce(
          Return(ByMove(MakePresentationMetadata(/*presented_frames=*/1))))
      .WillOnce(
          Return(ByMove(MakePresentationMetadata(/*presented_frames=*/2))));

  EXPECT_CALL(*fn1, Call(_, _)).WillOnce(testing::WithoutArgs([&] {
    order.push_back(1);
    vfc_requester().requestVideoFrameCallback(
        GetCallback(scope.GetScriptState(), fn3));
    SimulateFramePresented();
    SimulateVideoFrameCallback(now + base::Milliseconds(16));
    return ScriptValue();
  }));
  EXPECT_CALL(*fn2, Call(_, _)).WillOnce(testing::WithoutArgs([&] {
    order.push_back(2);
    return ScriptValue();
  }));
  EXPECT_CALL(*fn3, Call(_, _)).WillOnce(testing::WithoutArgs([&] {
    order.push_back(3);
    return ScriptValue();
  }));

  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), fn1));
  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), fn2));
  SimulateFramePresented();

  SimulateVideoFrameCallback(now);
  EXPECT_THAT(order, testing::ElementsAre(1, 2));

  // Rescheduling after the outer call finishes ensures `fn3` runs on the next
  // frame without needing another `SimulateFramePresented()` notification.
  SimulateVideoFrameCallback(now + base::Milliseconds(32));
  EXPECT_THAT(order, testing::ElementsAre(1, 2, 3));
}

TEST_F(VideoFrameCallbackRequesterImplTest,
       ReentrantOnExecutionClearedPlayerResetsDeferredExecution) {
  V8TestingScope scope;
  const base::TimeTicks now = base::TimeTicks::Now();

  auto* fn1 = MakeGarbageCollected<MockFunction>();
  auto* fn2 = MakeGarbageCollected<MockFunction>();

  EXPECT_CALL(*media_player(), RequestVideoFrameCallback()).Times(2);
  EXPECT_CALL(*media_player(), GetVideoFramePresentationMetadata())
      .WillOnce(
          Return(ByMove(MakePresentationMetadata(/*presented_frames=*/1))));

  EXPECT_CALL(*fn1, Call(_, _)).WillOnce(testing::WithoutArgs([&] {
    vfc_requester().requestVideoFrameCallback(
        GetCallback(scope.GetScriptState(), fn2));
    SimulateFramePresented();
    SimulateVideoFrameCallback(now + base::Milliseconds(16));
    vfc_requester().OnWebMediaPlayerCleared();
    return ScriptValue();
  }));
  EXPECT_CALL(*fn2, Call(_, _)).Times(0);

  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), fn1));
  SimulateFramePresented();

  SimulateVideoFrameCallback(now);
  // Clearing the player resets `deferred_execution_`, so outer `OnExecution()`
  // must not reschedule `fn2` for the next animation frame.
  SimulateVideoFrameCallback(now + base::Milliseconds(32));
}

TEST_F(VideoFrameCallbackRequesterImplTest,
       ReentrantOnExecutionWithEmptyCollectionDoesNotDefer) {
  V8TestingScope scope;
  const base::TimeTicks now = base::TimeTicks::Now();

  auto* fn1 = MakeGarbageCollected<MockFunction>();
  auto* canceled_fn = MakeGarbageCollected<MockFunction>();
  auto* later_fn = MakeGarbageCollected<MockFunction>();

  EXPECT_CALL(*media_player(), RequestVideoFrameCallback()).Times(3);
  EXPECT_CALL(*media_player(), GetVideoFramePresentationMetadata())
      .WillOnce(
          Return(ByMove(MakePresentationMetadata(/*presented_frames=*/1))));

  EXPECT_CALL(*fn1, Call(_, _)).WillOnce(testing::WithoutArgs([&] {
    int canceled_id = vfc_requester().requestVideoFrameCallback(
        GetCallback(scope.GetScriptState(), canceled_fn));
    SimulateFramePresented();
    vfc_requester().cancelVideoFrameCallback(canceled_id);
    // Re-enter `OnExecution()` while `callback_collection_->IsEmpty()` is true.
    SimulateVideoFrameCallback(now + base::Milliseconds(16));
    // Register a callback afterwards without presenting a new frame; it must
    // not be auto-scheduled by the empty re-entrant call above.
    vfc_requester().requestVideoFrameCallback(
        GetCallback(scope.GetScriptState(), later_fn));
    return ScriptValue();
  }));
  EXPECT_CALL(*canceled_fn, Call(_, _)).Times(0);
  EXPECT_CALL(*later_fn, Call(_, _)).Times(0);

  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), fn1));
  SimulateFramePresented();

  SimulateVideoFrameCallback(now);
  SimulateVideoFrameCallback(now + base::Milliseconds(32));
}

TEST_F(VideoFrameCallbackRequesterImplNullMediaPlayerTest, VerifyNoCrash) {
  V8TestingScope scope;

  auto* function = MakeGarbageCollected<MockFunction>();

  vfc_requester().requestVideoFrameCallback(
      GetCallback(scope.GetScriptState(), function));

  SimulateFramePresented();
  SimulateVideoFrameCallback(base::TimeTicks::Now());
}

}  // namespace blink
