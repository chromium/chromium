// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/speech/speech_recognition.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_glitch_info.h"
#include "media/base/audio_parameters.h"
#include "media/base/channel_layout.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/speech_recognition_audio_forwarder.mojom-blink.h"
#include "media/mojo/mojom/speech_recognition_recognition_context.mojom-blink.h"
#include "media/mojo/mojom/speech_recognition_result.mojom-blink.h"
#include "media/mojo/mojom/speech_recognizer.mojom-blink.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_speech_recognition_options.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track_impl.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_video_track.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_track.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_video_source.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_alternative.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_event.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_result.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_result_list.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component_impl.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

using AvailabilityStatus = media::mojom::blink::AvailabilityStatus;

constexpr char kDownloadActivationOutcomeHistogram[] =
    "Accessibility.WebSpeech.DownloadActivationOutcome";

// LINT.IfChange(WebSpeechDownloadActivationOutcome)
constexpr int kOutcomeBlockedNoTransientActivation = 0;
constexpr int kOutcomeBlockedNoStickyActivation = 1;
constexpr int kOutcomeRelaxed = 2;
constexpr int kOutcomeAllowedNoStickyActivation = 3;
// LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:WebSpeechDownloadActivationOutcome,
// //third_party/blink/renderer/modules/speech/speech_recognition.cc:WebSpeechDownloadActivationOutcome)

constexpr char kTransientActivationMessage[] =
    "NotAllowedError: Requires handling a user gesture when availability is "
    "\"downloadable\".";
constexpr char kStickyActivationMessage[] =
    "NotAllowedError: Requires sticky activation when availability is "
    "\"downloadable\".";

// Fake OnDeviceSpeechRecognition that reports a fixed availability status.
class FakeOnDeviceSpeechRecognition
    : public media::mojom::blink::OnDeviceSpeechRecognition {
 public:
  explicit FakeOnDeviceSpeechRecognition(AvailabilityStatus status)
      : status_(status) {}

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(
        this,
        mojo::PendingReceiver<media::mojom::blink::OnDeviceSpeechRecognition>(
            std::move(handle)));
  }

  bool install_called() const { return install_called_; }
  const Vector<String>& install_languages() const { return install_languages_; }

  // media::mojom::blink::OnDeviceSpeechRecognition:
  void Available(const Vector<String>& languages,
                 media::mojom::blink::SpeechRecognitionQuality quality,
                 AvailableCallback callback) override {
    std::move(callback).Run(status_);
  }

  void Install(const Vector<String>& languages,
               media::mojom::blink::SpeechRecognitionQuality quality,
               InstallCallback callback) override {
    install_called_ = true;
    install_languages_ = languages;
    std::move(callback).Run(true);
  }

 private:
  const AvailabilityStatus status_;
  bool install_called_ = false;
  Vector<String> install_languages_;
  mojo::ReceiverSet<media::mojom::blink::OnDeviceSpeechRecognition> receivers_;
};

// Registers `fake` with the browser interface broker and unregisters on
// destruction.
class ScopedFakeOnDeviceSpeechRecognition {
  STACK_ALLOCATED();

 public:
  ScopedFakeOnDeviceSpeechRecognition(V8TestingScope& scope,
                                      FakeOnDeviceSpeechRecognition* fake)
      : broker_(&scope.GetWindow().GetBrowserInterfaceBroker()) {
    CHECK(broker_->SetBinderForTesting(
        media::mojom::blink::OnDeviceSpeechRecognition::Name_,
        BindRepeating(&FakeOnDeviceSpeechRecognition::Bind, Unretained(fake))))
        << "A binder for OnDeviceSpeechRecognition is already registered; "
           "SetBinderForTesting() does not overwrite existing entries.";
  }

  ScopedFakeOnDeviceSpeechRecognition(
      const ScopedFakeOnDeviceSpeechRecognition&) = delete;
  ScopedFakeOnDeviceSpeechRecognition& operator=(
      const ScopedFakeOnDeviceSpeechRecognition&) = delete;

  ~ScopedFakeOnDeviceSpeechRecognition() {
    broker_->SetBinderForTesting(
        media::mojom::blink::OnDeviceSpeechRecognition::Name_, {});
  }

 private:
  const BrowserInterfaceBrokerProxy* broker_;
};

// Fake recognizer; `StopCapture()`/`Abort()` immediately notify `Ended()`.
class FakeSpeechRecognizer final
    : public media::mojom::blink::SpeechRecognizer,
      public media::mojom::blink::SpeechRecognitionSession {
 public:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<media::mojom::blink::SpeechRecognizer>(
                       std::move(handle)));
  }

  int start_count() const { return start_count_; }
  int stop_capture_count() const { return stop_capture_count_; }
  int abort_count() const { return abort_count_; }

  // media::mojom::blink::SpeechRecognizer:
  void Start(media::mojom::blink::StartSpeechRecognitionRequestParamsPtr params)
      override {
    ++start_count_;
    session_receiver_.reset();
    client_.reset();
    session_receiver_.Bind(std::move(params->session_receiver));
    client_.Bind(std::move(params->client));
    audio_forwarder_ = std::move(params->audio_forwarder);
  }

  // media::mojom::blink::SpeechRecognitionSession:
  void Abort() override {
    ++abort_count_;
    if (client_.is_bound()) {
      client_->Ended();
    }
  }

  void StopCapture() override {
    ++stop_capture_count_;
    if (client_.is_bound()) {
      client_->Ended();
    }
  }

  void UpdateRecognitionContext(
      media::mojom::blink::SpeechRecognitionRecognitionContextPtr) override {}

 private:
  int start_count_ = 0;
  int stop_capture_count_ = 0;
  int abort_count_ = 0;
  mojo::ReceiverSet<media::mojom::blink::SpeechRecognizer> receivers_;
  mojo::Receiver<media::mojom::blink::SpeechRecognitionSession>
      session_receiver_{this};
  mojo::Remote<media::mojom::blink::SpeechRecognitionSessionClient> client_;
  mojo::PendingReceiver<media::mojom::blink::SpeechRecognitionAudioForwarder>
      audio_forwarder_;
};

// Registers `fake` with the browser interface broker until destruction.
class ScopedFakeSpeechRecognizer {
  STACK_ALLOCATED();

 public:
  ScopedFakeSpeechRecognizer(V8TestingScope& scope, FakeSpeechRecognizer* fake)
      : broker_(&scope.GetWindow().GetBrowserInterfaceBroker()) {
    CHECK(broker_->SetBinderForTesting(
        media::mojom::blink::SpeechRecognizer::Name_,
        BindRepeating(&FakeSpeechRecognizer::Bind, Unretained(fake))))
        << "A binder for SpeechRecognizer is already registered; "
           "SetBinderForTesting() does not overwrite existing entries.";
  }

  ScopedFakeSpeechRecognizer(const ScopedFakeSpeechRecognizer&) = delete;
  ScopedFakeSpeechRecognizer& operator=(const ScopedFakeSpeechRecognizer&) =
      delete;

  ~ScopedFakeSpeechRecognizer() {
    broker_->SetBinderForTesting(media::mojom::blink::SpeechRecognizer::Name_,
                                 {});
  }

 private:
  const BrowserInterfaceBrokerProxy* broker_;
};

class FakeMediaStreamAudioSource final : public MediaStreamAudioSource {
 public:
  FakeMediaStreamAudioSource()
      : MediaStreamAudioSource(scheduler::GetSingleThreadTaskRunnerForTesting(),
                               /*is_local_source=*/true) {}

  void DeliverAudio() {
    const media::AudioParameters params(
        media::AudioParameters::AUDIO_PCM_LINEAR,
        media::ChannelLayoutConfig::Mono(), /*sample_rate=*/16000,
        /*frames_per_buffer=*/160);
    SetFormat(params);
    auto bus = media::AudioBus::Create(params);
    bus->Zero();
    DeliverDataToTracks(*bus, base::TimeTicks::Now(), {});
  }
};

class AbortRecognitionListener final : public NativeEventListener {
 public:
  explicit AbortRecognitionListener(SpeechRecognition* recognition)
      : recognition_(recognition) {}

  void Invoke(ExecutionContext*, Event*) override {
    ++count_;
    recognition_->abort();
  }

  int count() const { return count_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(recognition_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<SpeechRecognition> recognition_;
  int count_ = 0;
};

// Counts the number of times an event is dispatched.
class EventCounter final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

// Captures the `timeStamp` and `results` of each dispatched `result` event.
class ResultEventRecorder final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event* event) override {
    ++count_;
    last_time_stamp_ = event->PlatformTimeStamp();
    if (event->InterfaceName() ==
        event_interface_names::kSpeechRecognitionEvent) {
      last_results_ = static_cast<SpeechRecognitionEvent*>(event)->results();
    }
  }

  int count() const { return count_; }
  base::TimeTicks last_time_stamp() const { return last_time_stamp_; }
  SpeechRecognitionResultList* last_results() const {
    return last_results_.Get();
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(last_results_);
    NativeEventListener::Trace(visitor);
  }

 private:
  int count_ = 0;
  base::TimeTicks last_time_stamp_;
  Member<SpeechRecognitionResultList> last_results_;
};

media::mojom::blink::WebSpeechRecognitionResultPtr MakeResult(
    const String& utterance,
    bool is_provisional,
    std::optional<base::TimeDelta> audio_start_time,
    std::optional<base::TimeDelta> audio_end_time) {
  auto result = media::mojom::blink::WebSpeechRecognitionResult::New();
  result->is_provisional = is_provisional;
  result->audio_start_time = audio_start_time;
  result->audio_end_time = audio_end_time;

  auto hypothesis = media::mojom::blink::SpeechRecognitionHypothesis::New();
  hypothesis->utterance = utterance;
  hypothesis->confidence = 1.0;
  result->hypotheses.push_back(std::move(hypothesis));

  return result;
}

}  // namespace


class SpeechRecognitionTest : public PageTestBase {
 public:
  void SetUp() override { PageTestBase::SetUp(); }

  MockMediaStreamTrack* CreateAudioTrack(
      MediaStreamSource::ReadyState source_ready_state,
      MediaStreamSource::ReadyState track_ready_state) {
    auto* track = MakeGarbageCollected<MockMediaStreamTrack>();
    auto* source = MakeGarbageCollected<MediaStreamSource>(
        "id", MediaStreamSource::kTypeAudio, "name", false,
        /*platform_source=*/nullptr, source_ready_state);
    auto* component = MakeGarbageCollected<MediaStreamComponentImpl>(
        source, std::make_unique<MediaStreamAudioTrack>(true));
    track->SetComponent(component);
    track->SetReadyState(track_ready_state);
    track->SetEnded(track_ready_state == MediaStreamSource::kReadyStateEnded);
    return track;
  }

  struct RealAudioTrack {
    STACK_ALLOCATED();

   public:
    MediaStreamTrackImpl* track = nullptr;
    MediaStreamSource* source = nullptr;
    FakeMediaStreamAudioSource* platform_source = nullptr;
  };

  RealAudioTrack CreateRealAudioTrack(ExecutionContext* context) {
    auto platform_source = std::make_unique<FakeMediaStreamAudioSource>();
    FakeMediaStreamAudioSource* platform_source_ptr = platform_source.get();
    auto* source = MakeGarbageCollected<MediaStreamSource>(
        "id", MediaStreamSource::kTypeAudio, "name", /*remote=*/false,
        std::move(platform_source));
    auto* component = MakeGarbageCollected<MediaStreamComponentImpl>(
        source,
        std::make_unique<MediaStreamAudioTrack>(/*is_local_track=*/true));
    CHECK(platform_source_ptr->ConnectToInitializedTrack(component));
    auto* track =
        MakeGarbageCollected<MediaStreamTrackImpl>(context, component);
    RealAudioTrack result;
    result.track = track;
    result.source = source;
    result.platform_source = platform_source_ptr;
    return result;
  }
};

TEST_F(SpeechRecognitionTest, MediaStreamTrackAudioSinkCleanup) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track = CreateAudioTrack(
      MediaStreamSource::kReadyStateLive, MediaStreamSource::kReadyStateLive);
  auto* speech_recognition = SpeechRecognition::Create(window);
  auto* end_counter = MakeGarbageCollected<EventCounter>();
  auto* error_counter = MakeGarbageCollected<EventCounter>();
  speech_recognition->addEventListener(event_type_names::kEnd, end_counter);
  speech_recognition->addEventListener(event_type_names::kError, error_counter);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(1);
  EXPECT_CALL(*track, AddObserver(testing::_)).Times(1);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(1);

  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  speech_recognition->abort();
  EXPECT_EQ(end_counter->count(), 0);
  test::RunPendingTasks();
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_EQ(error_counter->count(), 0);

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest, StartWithMutedMediaStreamTrackSucceeds) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track = CreateAudioTrack(
      MediaStreamSource::kReadyStateMuted, MediaStreamSource::kReadyStateMuted);
  auto* speech_recognition = SpeechRecognition::Create(window);
  auto* end_counter = MakeGarbageCollected<EventCounter>();
  auto* error_counter = MakeGarbageCollected<EventCounter>();
  speech_recognition->addEventListener(event_type_names::kEnd, end_counter);
  speech_recognition->addEventListener(event_type_names::kError, error_counter);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(1);
  EXPECT_CALL(*track, AddObserver(testing::_)).Times(1);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(1);

  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  speech_recognition->abort();
  EXPECT_EQ(end_counter->count(), 0);
  test::RunPendingTasks();
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_EQ(error_counter->count(), 0);

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest,
       StopWithMutedMediaStreamTrackFiresEndAndAllowsRestart) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track = CreateAudioTrack(
      MediaStreamSource::kReadyStateMuted, MediaStreamSource::kReadyStateMuted);
  auto* speech_recognition = SpeechRecognition::Create(window);
  auto* end_counter = MakeGarbageCollected<EventCounter>();
  auto* error_counter = MakeGarbageCollected<EventCounter>();
  speech_recognition->addEventListener(event_type_names::kEnd, end_counter);
  speech_recognition->addEventListener(event_type_names::kError, error_counter);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(2);
  EXPECT_CALL(*track, AddObserver(testing::_)).Times(2);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(2);

  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  speech_recognition->stopFunction();
  EXPECT_EQ(end_counter->count(), 0);
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  // Calling start() before the asynchronous `end` event fires must throw
  // InvalidStateError because `started_` remains true until `Ended()` runs.
  DummyExceptionStateForTesting exception_state;
  speech_recognition->start(track, exception_state);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            exception_state.CodeAs<DOMExceptionCode>());

  test::RunPendingTasks();
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_EQ(error_counter->count(), 0);

  // Starting again after the muted track session ended should succeed.
  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  speech_recognition->abort();
  test::RunPendingTasks();
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
  EXPECT_EQ(end_counter->count(), 2);

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest,
       StartWithSecondTrackWhileActiveThrowsAndPreservesFirstTrack) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track1 = CreateAudioTrack(
      MediaStreamSource::kReadyStateLive, MediaStreamSource::kReadyStateLive);
  MockMediaStreamTrack* track2 = CreateAudioTrack(
      MediaStreamSource::kReadyStateLive, MediaStreamSource::kReadyStateLive);
  auto* speech_recognition = SpeechRecognition::Create(window);

  EXPECT_CALL(*track1, RegisterSink(testing::_)).Times(1);
  EXPECT_CALL(*track1, AddObserver(testing::_)).Times(1);
  EXPECT_CALL(*track1, UnregisterSink(testing::_)).Times(1);
  EXPECT_CALL(*track2, RegisterSink(testing::_)).Times(0);
  EXPECT_CALL(*track2, AddObserver(testing::_)).Times(0);
  EXPECT_CALL(*track2, UnregisterSink(testing::_)).Times(0);

  speech_recognition->start(track1, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  // Calling start(track2) while track1 is active throws InvalidStateError and
  // must not overwrite `stream_track_`, so aborting still cleans up track1.
  speech_recognition->start(track2, scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());

  speech_recognition->abort();
  test::RunPendingTasks();
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  testing::Mock::VerifyAndClearExpectations(track1);
  testing::Mock::VerifyAndClearExpectations(track2);
  testing::Mock::AllowLeak(track1);
  testing::Mock::AllowLeak(track2);
}

TEST_F(SpeechRecognitionTest,
       StartWithoutTrackAfterTrackSessionDoesNotReuseTrack) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track = CreateAudioTrack(
      MediaStreamSource::kReadyStateLive, MediaStreamSource::kReadyStateLive);
  auto* speech_recognition = SpeechRecognition::Create(window);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(1);
  EXPECT_CALL(*track, AddObserver(testing::_)).Times(1);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(1);

  speech_recognition->start(track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  speech_recognition->abort();
  test::RunPendingTasks();
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  // Subsequent no-arg start() should use microphone capture rather than
  // reusing `track`.
  speech_recognition->start(scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  speech_recognition->abort();

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest, StartWithEndedMediaStreamTrackThrows) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track = CreateAudioTrack(
      MediaStreamSource::kReadyStateEnded, MediaStreamSource::kReadyStateEnded);
  auto* speech_recognition = SpeechRecognition::Create(window);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(0);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(0);

  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest,
       StartWithStoppedTrackOnLiveMediaStreamSourceThrows) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track = CreateAudioTrack(
      MediaStreamSource::kReadyStateLive, MediaStreamSource::kReadyStateEnded);
  auto* speech_recognition = SpeechRecognition::Create(window);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(0);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(0);

  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest,
       StartWithLiveTrackOnEndedMediaStreamSourceThrows) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  MockMediaStreamTrack* track = CreateAudioTrack(
      MediaStreamSource::kReadyStateEnded, MediaStreamSource::kReadyStateLive);
  auto* speech_recognition = SpeechRecognition::Create(window);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(0);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(0);

  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest, StartWithVideoMediaStreamTrackThrows) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  V8TestingScope scope;
  LocalDOMWindow* window = &scope.GetWindow();

  auto* track = MakeGarbageCollected<MockMediaStreamTrack>();
  auto video_source =
      std::make_unique<testing::NiceMock<MockMediaStreamVideoSource>>();
  auto* video_source_ptr = video_source.get();
  auto* source = MakeGarbageCollected<MediaStreamSource>(
      "id", MediaStreamSource::kTypeVideo, "name", false,
      std::move(video_source), MediaStreamSource::kReadyStateLive);
  auto* component = MakeGarbageCollected<MediaStreamComponentImpl>(
      source,
      std::make_unique<MediaStreamVideoTrack>(
          video_source_ptr, MediaStreamVideoSource::ConstraintsOnceCallback(),
          /*enabled=*/true));
  track->SetComponent(component);
  track->SetReadyState(MediaStreamSource::kReadyStateLive);
  track->SetEnded(false);

  auto* speech_recognition = SpeechRecognition::Create(window);

  EXPECT_CALL(*track, RegisterSink(testing::_)).Times(0);
  EXPECT_CALL(*track, UnregisterSink(testing::_)).Times(0);

  speech_recognition->start(track, scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  testing::Mock::VerifyAndClearExpectations(track);
  testing::Mock::AllowLeak(track);
}

TEST_F(SpeechRecognitionTest, ActiveSessionStopsWhenTrackSourceEnds) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  FakeSpeechRecognizer fake_recognizer;
  V8TestingScope scope;
  ScopedFakeSpeechRecognizer scoped_recognizer(scope, &fake_recognizer);
  LocalDOMWindow* window = &scope.GetWindow();

  RealAudioTrack real_track = CreateRealAudioTrack(window);
  Persistent<SpeechRecognition> speech_recognition =
      SpeechRecognition::Create(window);
  Persistent<EventCounter> end_counter = MakeGarbageCollected<EventCounter>();
  Persistent<EventCounter> error_counter = MakeGarbageCollected<EventCounter>();
  speech_recognition->addEventListener(event_type_names::kEnd,
                                       end_counter.Get());
  speech_recognition->addEventListener(event_type_names::kError,
                                       error_counter.Get());

  speech_recognition->start(real_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  real_track.platform_source->DeliverAudio();
  test::RunPendingTasks();
  ASSERT_EQ(fake_recognizer.start_count(), 1);

  // Muting, unmuting, and disabling must not end the session.
  real_track.source->SetReadyState(MediaStreamSource::kReadyStateMuted);
  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 0);
  EXPECT_EQ(end_counter->count(), 0);
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  real_track.source->SetReadyState(MediaStreamSource::kReadyStateLive);
  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 0);
  EXPECT_EQ(end_counter->count(), 0);

  real_track.track->setEnabled(false);
  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 0);
  EXPECT_EQ(end_counter->count(), 0);
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  real_track.platform_source->StopSource();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 0);
  EXPECT_EQ(end_counter->count(), 0);
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 1);
  EXPECT_EQ(fake_recognizer.abort_count(), 0);
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  // Destroying a cross-frame track's ExecutionContext also ends the session.
  auto other_page = std::make_unique<DummyPageHolder>();
  RealAudioTrack cross_frame_track =
      CreateRealAudioTrack(other_page->GetFrame().DomWindow());
  speech_recognition->start(cross_frame_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  cross_frame_track.platform_source->DeliverAudio();
  test::RunPendingTasks();
  ASSERT_EQ(fake_recognizer.start_count(), 2);

  other_page.reset();
  // Collecting the destroyed context makes `Ended()` revert to false; the
  // queued stop must still run without re-checking the track.
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 1);
  EXPECT_EQ(end_counter->count(), 1);

  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 2);
  EXPECT_EQ(fake_recognizer.abort_count(), 0);
  EXPECT_EQ(end_counter->count(), 2);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
}

TEST_F(SpeechRecognitionTest, SessionEndsWhenTrackStopped) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  FakeSpeechRecognizer fake_recognizer;
  V8TestingScope scope;
  ScopedFakeSpeechRecognizer scoped_recognizer(scope, &fake_recognizer);
  LocalDOMWindow* window = &scope.GetWindow();

  RealAudioTrack active_track = CreateRealAudioTrack(window);
  auto* speech_recognition = SpeechRecognition::Create(window);
  auto* end_counter = MakeGarbageCollected<EventCounter>();
  auto* error_counter = MakeGarbageCollected<EventCounter>();
  speech_recognition->addEventListener(event_type_names::kEnd, end_counter);
  speech_recognition->addEventListener(event_type_names::kError, error_counter);

  speech_recognition->start(active_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  active_track.platform_source->DeliverAudio();
  test::RunPendingTasks();
  ASSERT_EQ(fake_recognizer.start_count(), 1);

  active_track.track->stopTrack(window);
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 0);
  EXPECT_EQ(end_counter->count(), 0);
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 1);
  EXPECT_EQ(fake_recognizer.abort_count(), 0);
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  // Stopping a track before any audio buffer arrives ends locally without
  // starting the recognizer.
  RealAudioTrack silent_track = CreateRealAudioTrack(window);
  speech_recognition->start(silent_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());

  silent_track.track->stopTrack(window);
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.start_count(), 1);
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 1);
  EXPECT_EQ(end_counter->count(), 2);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  // A queued `OnTrackEnded()` from a previous track must not stop a new
  // session started after an intervening `Ended()`.
  RealAudioTrack stale_track = CreateRealAudioTrack(window);
  RealAudioTrack replacement_track = CreateRealAudioTrack(window);
  speech_recognition->start(stale_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  stale_track.platform_source->DeliverAudio();
  test::RunPendingTasks();
  ASSERT_EQ(fake_recognizer.start_count(), 2);

  stale_track.track->stopTrack(window);
  speech_recognition->Ended();
  EXPECT_EQ(end_counter->count(), 3);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  speech_recognition->start(replacement_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  replacement_track.platform_source->DeliverAudio();
  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.start_count(), 3);
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 1);
  EXPECT_EQ(fake_recognizer.abort_count(), 0);
  EXPECT_EQ(end_counter->count(), 3);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_TRUE(speech_recognition->HasPendingActivity());

  replacement_track.track->stopTrack(window);
  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 2);
  EXPECT_EQ(fake_recognizer.abort_count(), 0);
  EXPECT_EQ(end_counter->count(), 4);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
}

TEST_F(SpeechRecognitionTest, AbortInTrackEndedListenerWinsOverImplicitStop) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  FakeSpeechRecognizer fake_recognizer;
  V8TestingScope scope;
  ScopedFakeSpeechRecognizer scoped_recognizer(scope, &fake_recognizer);
  LocalDOMWindow* window = &scope.GetWindow();

  RealAudioTrack real_track = CreateRealAudioTrack(window);
  auto* speech_recognition = SpeechRecognition::Create(window);
  auto* end_counter = MakeGarbageCollected<EventCounter>();
  auto* error_counter = MakeGarbageCollected<EventCounter>();
  auto* abort_listener =
      MakeGarbageCollected<AbortRecognitionListener>(speech_recognition);
  speech_recognition->addEventListener(event_type_names::kEnd, end_counter);
  speech_recognition->addEventListener(event_type_names::kError, error_counter);
  real_track.track->addEventListener(event_type_names::kEnded, abort_listener);

  speech_recognition->start(real_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  real_track.platform_source->DeliverAudio();
  test::RunPendingTasks();
  ASSERT_EQ(fake_recognizer.start_count(), 1);

  real_track.platform_source->StopSource();
  EXPECT_EQ(abort_listener->count(), 1);
  EXPECT_EQ(end_counter->count(), 0);

  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.abort_count(), 1);
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 0);
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
}

TEST_F(SpeechRecognitionTest, TrackEndedDuringAvailabilityCheckEndsCleanly) {
  ScopedMediaStreamTrackWebSpeechForTest media_stream_track_web_speech(true);

  FakeOnDeviceSpeechRecognition fake_on_device(AvailabilityStatus::kAvailable);
  FakeSpeechRecognizer fake_recognizer;
  V8TestingScope scope(KURL("https://example.com/"));
  ScopedFakeOnDeviceSpeechRecognition scoped_on_device(scope, &fake_on_device);
  ScopedFakeSpeechRecognizer scoped_recognizer(scope, &fake_recognizer);
  LocalDOMWindow* window = &scope.GetWindow();

  RealAudioTrack real_track = CreateRealAudioTrack(window);
  auto* speech_recognition = SpeechRecognition::Create(window);
  auto* end_counter = MakeGarbageCollected<EventCounter>();
  auto* error_counter = MakeGarbageCollected<EventCounter>();
  speech_recognition->addEventListener(event_type_names::kEnd, end_counter);
  speech_recognition->addEventListener(event_type_names::kError, error_counter);
  speech_recognition->setProcessLocally(true);
  speech_recognition->setLang("en-US");

  speech_recognition->start(real_track.track, scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  EXPECT_FALSE(speech_recognition->HasPendingActivity());

  // End the track before the async availability check completes.
  real_track.platform_source->StopSource();
  EXPECT_EQ(end_counter->count(), 0);

  test::RunPendingTasks();
  EXPECT_EQ(fake_recognizer.start_count(), 0);
  EXPECT_EQ(fake_recognizer.stop_capture_count(), 0);
  EXPECT_EQ(end_counter->count(), 1);
  EXPECT_EQ(error_counter->count(), 0);
  EXPECT_FALSE(speech_recognition->HasPendingActivity());
}

// Tests user activation requirements for SpeechRecognition.install().
class SpeechRecognitionInstallTest : public testing::Test {
 protected:
  SpeechRecognitionOptions* CreateOptions(V8TestingScope& scope) {
    auto* options = SpeechRecognitionOptions::Create(scope.GetIsolate());
    options->setLangs(Vector<String>{"en-US"});
    options->setProcessLocally(true);
    return options;
  }

  // Grants sticky activation only.
  void GrantStickyActivationOnly(V8TestingScope& scope) {
    LocalFrame::NotifyUserActivation(
        &scope.GetFrame(), mojom::UserActivationNotificationType::kTest);
    LocalFrame::ConsumeTransientUserActivation(&scope.GetFrame());
    ASSERT_TRUE(scope.GetFrame().HasStickyUserActivation());
    ASSERT_FALSE(LocalFrame::HasTransientUserActivation(&scope.GetFrame()));
  }

  test::TaskEnvironment task_environment_;
};

// The relaxed path still requires sticky activation.
TEST_F(SpeechRecognitionInstallTest, RelaxedRequiresStickyActivation) {
  FakeOnDeviceSpeechRecognition fake(
      AvailabilityStatus::kDownloadableWithoutTransientUserActivation);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  ASSERT_FALSE(scope.GetFrame().HasStickyUserActivation());

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_EQ(kStickyActivationMessage, tester.ValueAsString());
  EXPECT_FALSE(fake.install_called());
  histogram_tester.ExpectUniqueSample(kDownloadActivationOutcomeHistogram,
                                      kOutcomeBlockedNoStickyActivation, 1);
}

// Install succeeds with sticky activation on the relaxed path.
TEST_F(SpeechRecognitionInstallTest, RelaxedAllowedWithStickyActivation) {
  FakeOnDeviceSpeechRecognition fake(
      AvailabilityStatus::kDownloadableWithoutTransientUserActivation);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  ASSERT_NO_FATAL_FAILURE(GrantStickyActivationOnly(scope));

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(fake.install_called());
  EXPECT_EQ(Vector<String>{"en-US"}, fake.install_languages());
  histogram_tester.ExpectUniqueSample(kDownloadActivationOutcomeHistogram,
                                      kOutcomeRelaxed, 1);
}

// Kill switch restores requiring no activation on the relaxed path.
TEST_F(SpeechRecognitionInstallTest, RelaxedAllowedWithKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      media::kOnDeviceWebSpeechRequiresStickyActivation);

  FakeOnDeviceSpeechRecognition fake(
      AvailabilityStatus::kDownloadableWithoutTransientUserActivation);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  ASSERT_FALSE(scope.GetFrame().HasStickyUserActivation());

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(fake.install_called());
  // Records missing sticky activation even when requirement is disabled.
  histogram_tester.ExpectUniqueSample(kDownloadActivationOutcomeHistogram,
                                      kOutcomeAllowedNoStickyActivation, 1);
}

// Relaxed path does not consume transient activation.
TEST_F(SpeechRecognitionInstallTest, RelaxedDoesNotConsumeTransientActivation) {
  FakeOnDeviceSpeechRecognition fake(
      AvailabilityStatus::kDownloadableWithoutTransientUserActivation);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  LocalFrame::NotifyUserActivation(
      &scope.GetFrame(), mojom::UserActivationNotificationType::kTest);

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(fake.install_called());
  EXPECT_TRUE(LocalFrame::HasTransientUserActivation(&scope.GetFrame()));
  // Nothing recorded when transient activation is present.
  histogram_tester.ExpectTotalCount(kDownloadActivationOutcomeHistogram, 0);
}

// Unrelaxed downloads require transient activation; sticky is insufficient.
TEST_F(SpeechRecognitionInstallTest, DownloadableRequiresTransientActivation) {
  FakeOnDeviceSpeechRecognition fake(AvailabilityStatus::kDownloadable);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  ASSERT_NO_FATAL_FAILURE(GrantStickyActivationOnly(scope));

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_EQ(kTransientActivationMessage, tester.ValueAsString());
  EXPECT_FALSE(fake.install_called());
  histogram_tester.ExpectUniqueSample(kDownloadActivationOutcomeHistogram,
                                      kOutcomeBlockedNoTransientActivation, 1);
}

// Unrelaxed path consumes transient activation.
TEST_F(SpeechRecognitionInstallTest, DownloadableConsumesTransientActivation) {
  FakeOnDeviceSpeechRecognition fake(AvailabilityStatus::kDownloadable);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  LocalFrame::NotifyUserActivation(
      &scope.GetFrame(), mojom::UserActivationNotificationType::kTest);

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(fake.install_called());
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&scope.GetFrame()));
  histogram_tester.ExpectTotalCount(kDownloadActivationOutcomeHistogram, 0);
}

// An already installed language pack needs no activation at all.
TEST_F(SpeechRecognitionInstallTest, AvailableRequiresNoActivation) {
  FakeOnDeviceSpeechRecognition fake(AvailabilityStatus::kAvailable);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  ASSERT_FALSE(scope.GetFrame().HasStickyUserActivation());

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(fake.install_called());
  histogram_tester.ExpectTotalCount(kDownloadActivationOutcomeHistogram, 0);
}

// An unsupported language resolves with false without attempting an install.
TEST_F(SpeechRecognitionInstallTest, UnavailableResolvesFalse) {
  FakeOnDeviceSpeechRecognition fake(AvailabilityStatus::kUnavailable);
  V8TestingScope scope(KURL("https://example.com/"));
  base::HistogramTester histogram_tester;
  ScopedFakeOnDeviceSpeechRecognition scoped_fake(scope, &fake);

  ScriptPromiseTester tester(
      scope.GetScriptState(),
      SpeechRecognition::install(scope.GetScriptState(), CreateOptions(scope),
                                 scope.GetExceptionState()),
      &scope.GetExceptionState());
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_EQ("false", tester.ValueAsString());
  EXPECT_FALSE(fake.install_called());
  histogram_tester.ExpectTotalCount(kDownloadActivationOutcomeHistogram, 0);
}

TEST_F(SpeechRecognitionTest, ResultEventTimeStampUsesRecognitionEndTime) {
  ScopedWebSpeechTimestampsForTest scoped_timestamps(true);
  V8TestingScope scope;
  auto* speech_recognition = SpeechRecognition::Create(&scope.GetWindow());

  auto* recorder = MakeGarbageCollected<ResultEventRecorder>();
  speech_recognition->addEventListener(event_type_names::kResult, recorder);

  // Bracket the audio start so we know the time origin to within a window.
  const base::TimeTicks before_audio_start = base::TimeTicks::Now();
  speech_recognition->AudioStarted();
  const base::TimeTicks after_audio_start = base::TimeTicks::Now();

  constexpr base::TimeDelta kAudioStartTime = base::Milliseconds(5);
  constexpr base::TimeDelta kAudioEndTime = base::Milliseconds(15);
  // Results arrive after the speech they describe.
  base::PlatformThread::Sleep(kAudioEndTime + base::Milliseconds(5));

  Vector<media::mojom::blink::WebSpeechRecognitionResultPtr> results;
  results.push_back(MakeResult("hello world", /*is_provisional=*/false,
                               kAudioStartTime, kAudioEndTime));
  speech_recognition->ResultRetrieved(std::move(results));

  ASSERT_EQ(recorder->count(), 1);
  // The event is stamped with the audio time origin plus the recognizer's
  // reported end offset, not with the time the event was constructed.
  EXPECT_GE(recorder->last_time_stamp(), before_audio_start + kAudioEndTime);
  EXPECT_LE(recorder->last_time_stamp(), after_audio_start + kAudioEndTime);
}

TEST_F(SpeechRecognitionTest, ResultEventTimeStampUsesLatestEndTime) {
  ScopedWebSpeechTimestampsForTest scoped_timestamps(true);
  V8TestingScope scope;
  auto* speech_recognition = SpeechRecognition::Create(&scope.GetWindow());

  auto* recorder = MakeGarbageCollected<ResultEventRecorder>();
  speech_recognition->addEventListener(event_type_names::kResult, recorder);

  const base::TimeTicks before_audio_start = base::TimeTicks::Now();
  speech_recognition->AudioStarted();
  const base::TimeTicks after_audio_start = base::TimeTicks::Now();

  constexpr base::TimeDelta kFinalEndTime = base::Milliseconds(5);
  constexpr base::TimeDelta kProvisionalEndTime = base::Milliseconds(15);
  base::PlatformThread::Sleep(kProvisionalEndTime + base::Milliseconds(5));

  Vector<media::mojom::blink::WebSpeechRecognitionResultPtr> results;
  results.push_back(MakeResult("final", /*is_provisional=*/false,
                               base::Milliseconds(0), kFinalEndTime));
  results.push_back(MakeResult("provisional", /*is_provisional=*/true,
                               kFinalEndTime, kProvisionalEndTime));
  speech_recognition->ResultRetrieved(std::move(results));

  ASSERT_EQ(recorder->count(), 1);
  // The newest audio in the batch determines the event time.
  EXPECT_GE(recorder->last_time_stamp(),
            before_audio_start + kProvisionalEndTime);
  EXPECT_LE(recorder->last_time_stamp(),
            after_audio_start + kProvisionalEndTime);
}

TEST_F(SpeechRecognitionTest, ResultEventTimeStampNotLaterThanNow) {
  ScopedWebSpeechTimestampsForTest scoped_timestamps(true);
  V8TestingScope scope;
  auto* speech_recognition = SpeechRecognition::Create(&scope.GetWindow());

  auto* recorder = MakeGarbageCollected<ResultEventRecorder>();
  speech_recognition->addEventListener(event_type_names::kResult, recorder);

  speech_recognition->AudioStarted();

  Vector<media::mojom::blink::WebSpeechRecognitionResultPtr> results;
  results.push_back(MakeResult("hello world", /*is_provisional=*/true,
                               base::Milliseconds(0), base::Seconds(10)));
  speech_recognition->ResultRetrieved(std::move(results));
  const base::TimeTicks after_dispatch = base::TimeTicks::Now();

  ASSERT_EQ(recorder->count(), 1);
  // An end offset past the current time is clamped to the dispatch time.
  EXPECT_LE(recorder->last_time_stamp(), after_dispatch);
}

TEST_F(SpeechRecognitionTest,
       ResultEventTimeStampIgnoresTimestampsWhenDisabled) {
  ScopedWebSpeechTimestampsForTest scoped_timestamps(false);
  V8TestingScope scope;
  auto* speech_recognition = SpeechRecognition::Create(&scope.GetWindow());

  auto* recorder = MakeGarbageCollected<ResultEventRecorder>();
  speech_recognition->addEventListener(event_type_names::kResult, recorder);

  speech_recognition->AudioStarted();
  base::PlatformThread::Sleep(base::Milliseconds(20));

  Vector<media::mojom::blink::WebSpeechRecognitionResultPtr> results;
  results.push_back(MakeResult("hello world", /*is_provisional=*/false,
                               base::Milliseconds(0), base::Milliseconds(5)));

  const base::TimeTicks before_dispatch = base::TimeTicks::Now();
  speech_recognition->ResultRetrieved(std::move(results));
  const base::TimeTicks after_dispatch = base::TimeTicks::Now();

  ASSERT_EQ(recorder->count(), 1);
  // With result timestamps disabled, the event uses the dispatch time.
  EXPECT_GE(recorder->last_time_stamp(), before_dispatch);
  EXPECT_LE(recorder->last_time_stamp(), after_dispatch);
}

TEST_F(SpeechRecognitionTest, ResultEventTimeStampFallsBackWithoutTimestamps) {
  V8TestingScope scope;
  auto* speech_recognition = SpeechRecognition::Create(&scope.GetWindow());

  auto* recorder = MakeGarbageCollected<ResultEventRecorder>();
  speech_recognition->addEventListener(event_type_names::kResult, recorder);

  speech_recognition->AudioStarted();

  Vector<media::mojom::blink::WebSpeechRecognitionResultPtr> results;
  results.push_back(MakeResult("hello world", /*is_provisional=*/false,
                               /*audio_start_time=*/std::nullopt,
                               /*audio_end_time=*/std::nullopt));

  const base::TimeTicks before_dispatch = base::TimeTicks::Now();
  speech_recognition->ResultRetrieved(std::move(results));
  const base::TimeTicks after_dispatch = base::TimeTicks::Now();

  ASSERT_EQ(recorder->count(), 1);
  // Without recognizer timestamps the event falls back to the dispatch time.
  EXPECT_GE(recorder->last_time_stamp(), before_dispatch);
  EXPECT_LE(recorder->last_time_stamp(), after_dispatch);
}

TEST_F(SpeechRecognitionTest,
       ResultSpeechTimestampsReportedInSecondsAndQuantized) {
  HeapVector<Member<SpeechRecognitionAlternative>> alternatives;
  alternatives.push_back(
      MakeGarbageCollected<SpeechRecognitionAlternative>("hello", 1.0));

  // Exact multiples of the 2ms quantization interval are preserved in seconds.
  auto* exact_result = SpeechRecognitionResult::Create(
      alternatives, /*final=*/true, base::Milliseconds(500),
      base::Milliseconds(1500));
  EXPECT_DOUBLE_EQ(exact_result->speechStartTime(), 0.5);
  EXPECT_DOUBLE_EQ(exact_result->speechEndTime(), 1.5);

  // Sub-2ms timestamps floor (rather than round) to the nearest 2ms multiple.
  auto* sub_interval_result = SpeechRecognitionResult::Create(
      alternatives, /*final=*/true, base::Microseconds(1999),
      base::Microseconds(3999));
  EXPECT_DOUBLE_EQ(sub_interval_result->speechStartTime(), 0.0);
  EXPECT_DOUBLE_EQ(sub_interval_result->speechEndTime(), 0.002);

  auto* fractional_result = SpeechRecognitionResult::Create(
      alternatives, /*final=*/false, base::Microseconds(123700),
      base::Microseconds(125999));
  EXPECT_DOUBLE_EQ(fractional_result->speechStartTime(), 0.122);
  EXPECT_DOUBLE_EQ(fractional_result->speechEndTime(), 0.124);
}

TEST_F(SpeechRecognitionTest, ResultSpeechTimestampsDefaultToZeroWhenMissing) {
  HeapVector<Member<SpeechRecognitionAlternative>> alternatives;

  auto* missing_both = SpeechRecognitionResult::Create(
      alternatives, /*final=*/true, /*speech_start_time=*/std::nullopt,
      /*speech_end_time=*/std::nullopt);
  EXPECT_DOUBLE_EQ(missing_both->speechStartTime(), 0.0);
  EXPECT_DOUBLE_EQ(missing_both->speechEndTime(), 0.0);

  auto* missing_start = SpeechRecognitionResult::Create(
      alternatives, /*final=*/true, /*speech_start_time=*/std::nullopt,
      base::Milliseconds(800));
  EXPECT_DOUBLE_EQ(missing_start->speechStartTime(), 0.0);
  EXPECT_DOUBLE_EQ(missing_start->speechEndTime(), 0.8);

  auto* missing_end = SpeechRecognitionResult::Create(
      alternatives, /*final=*/true, base::Milliseconds(400),
      /*speech_end_time=*/std::nullopt);
  EXPECT_DOUBLE_EQ(missing_end->speechStartTime(), 0.4);
  EXPECT_DOUBLE_EQ(missing_end->speechEndTime(), 0.0);
}

TEST_F(SpeechRecognitionTest, ResultRetrievedPlumbsSpeechTimestampsToResults) {
  V8TestingScope scope;
  auto* speech_recognition = SpeechRecognition::Create(&scope.GetWindow());

  auto* recorder = MakeGarbageCollected<ResultEventRecorder>();
  speech_recognition->addEventListener(event_type_names::kResult, recorder);

  speech_recognition->AudioStarted();

  Vector<media::mojom::blink::WebSpeechRecognitionResultPtr> results;
  results.push_back(MakeResult("hello", /*is_provisional=*/false,
                               base::Microseconds(501500),
                               base::Microseconds(1503900)));
  results.push_back(MakeResult("world", /*is_provisional=*/true,
                               base::Milliseconds(1504),
                               base::Microseconds(2751200)));
  results.push_back(MakeResult("untimestamped", /*is_provisional=*/true,
                               /*audio_start_time=*/std::nullopt,
                               /*audio_end_time=*/std::nullopt));
  speech_recognition->ResultRetrieved(std::move(results));

  ASSERT_EQ(recorder->count(), 1);
  SpeechRecognitionResultList* event_results = recorder->last_results();
  ASSERT_NE(event_results, nullptr);
  ASSERT_EQ(event_results->length(), 3u);

  SpeechRecognitionResult* first = event_results->item(0);
  EXPECT_TRUE(first->isFinal());
  EXPECT_DOUBLE_EQ(first->speechStartTime(), 0.5);
  EXPECT_DOUBLE_EQ(first->speechEndTime(), 1.502);

  SpeechRecognitionResult* second = event_results->item(1);
  EXPECT_FALSE(second->isFinal());
  EXPECT_DOUBLE_EQ(second->speechStartTime(), 1.504);
  EXPECT_DOUBLE_EQ(second->speechEndTime(), 2.75);

  SpeechRecognitionResult* third = event_results->item(2);
  EXPECT_FALSE(third->isFinal());
  EXPECT_DOUBLE_EQ(third->speechStartTime(), 0.0);
  EXPECT_DOUBLE_EQ(third->speechEndTime(), 0.0);
}

}  // namespace blink
