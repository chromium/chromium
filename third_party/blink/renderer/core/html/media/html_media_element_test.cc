// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/media/html_media_element.h"

#include <optional>

#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time_override.h"
#include "base/unguessable_token.h"
#include "media/base/cdm_config.h"
#include "media/base/media_content_type.h"
#include "media/base/media_switches.h"
#include "media/base/media_track.h"
#include "media/mojo/mojom/media_player.mojom-blink.h"
#include "partition_alloc/partition_alloc.h"
#include "services/media_session/public/mojom/media_session.mojom-blink.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/autoplay/autoplay.mojom-blink.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/page/page.mojom-blink.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_audio_source_provider_impl.h"
#include "third_party/blink/public/platform/web_media_player.h"
#include "third_party/blink/public/platform/web_media_player_source.h"
#include "third_party/blink/public/web/web_navigation_params.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/css/css_default_style_sheets.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_state_observer.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_source_element.h"
#include "third_party/blink/renderer/core/html/media/html_audio_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_test_helper.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/html/media/media_controls.h"
#include "third_party/blink/renderer/core/html/media/media_error.h"
#include "third_party/blink/renderer/core/html/media/media_source_attachment.h"
#include "third_party/blink/renderer/core/html/media/media_source_handle.h"
#include "third_party/blink/renderer/core/html/media/media_video_visibility_tracker.h"
#include "third_party/blink/renderer/core/html/time_ranges.h"
#include "third_party/blink/renderer/core/html/track/audio_track_list.h"
#include "third_party/blink/renderer/core/html/track/text_track.h"
#include "third_party/blink/renderer/core/html/track/text_track_list.h"
#include "third_party/blink/renderer/core/html/track/video_track_list.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_observer_entry.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/loader/frame_loader.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/audio/audio_bus.h"
#include "third_party/blink/renderer/platform/audio/audio_source_provider_client.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/trace_wrapper_v8_reference.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/heap/thread_state_scopes.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"
#include "third_party/blink/renderer/platform/network/network_state_notifier.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/testing/empty_web_media_player.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/allocator/partitions.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "ui/gfx/geometry/size.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-promise.h"

using ::testing::_;
using ::testing::AnyNumber;
using ::testing::NanSensitiveDoubleEq;
using ::testing::Return;

namespace blink {

namespace {

class AdoptOnLifecycleStateChangeObserver final
    : public GarbageCollected<AdoptOnLifecycleStateChangeObserver>,
      public ExecutionContextLifecycleStateObserver {
 public:
  AdoptOnLifecycleStateChangeObserver(ExecutionContext* context,
                                      Document* target_document,
                                      HTMLMediaElement* element)
      : ExecutionContextLifecycleStateObserver(context),
        target_document_(target_document),
        element_(element) {
    UpdateStateIfNeeded();
  }

  void ContextLifecycleStateChanged(mojom::blink::FrameLifecycleState) final {
    if (!ran_) {
      ran_ = true;
      target_document_->adoptNode(element_, ASSERT_NO_EXCEPTION);
    }
  }

  void ContextDestroyed() final {}

  bool ran() const { return ran_; }

  void Trace(Visitor* visitor) const final {
    ExecutionContextLifecycleStateObserver::Trace(visitor);
    visitor->Trace(target_document_);
    visitor->Trace(element_);
  }

 private:
  Member<Document> target_document_;
  Member<HTMLMediaElement> element_;
  bool ran_ = false;
};

// Helper to simulate a Mojo IPC message from the Browser process.
void SimulateRequestPlay(HTMLMediaElement* element, bool triggered_by_user) {
  static_cast<media::mojom::blink::MediaPlayer*>(element)->RequestPlay(
      triggered_by_user);
}

void SimulateRequestPause(HTMLMediaElement* element, bool triggered_by_user) {
  static_cast<media::mojom::blink::MediaPlayer*>(element)->RequestPause(
      triggered_by_user);
}

void SimulateRequestSeekForward(HTMLMediaElement* element,
                                base::TimeDelta seek_time) {
  static_cast<media::mojom::blink::MediaPlayer*>(element)->RequestSeekForward(
      seek_time);
}

void SimulateRequestSeekBackward(HTMLMediaElement* element,
                                 base::TimeDelta seek_time) {
  static_cast<media::mojom::blink::MediaPlayer*>(element)->RequestSeekBackward(
      seek_time);
}

void SimulateRequestSeekTo(HTMLMediaElement* element,
                           base::TimeDelta seek_time) {
  static_cast<media::mojom::blink::MediaPlayer*>(element)->RequestSeekTo(
      seek_time);
}

class EventCountingListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

class PlayOnPrerenderActivation final : public NativeEventListener {
 public:
  PlayOnPrerenderActivation(HTMLMediaElement* media,
                            ScriptState* script_state,
                            bool should_pause_after_play)
      : media_(media),
        script_state_(script_state),
        should_pause_after_play_(should_pause_after_play) {}

  void Invoke(ExecutionContext*, Event*) override {
    auto promise = media_->playForBindings(script_state_);
    promise.MarkAsSilent();
    EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
    EXPECT_TRUE(media_->paused());
    promise_.Reset(script_state_->GetIsolate(), promise.V8Promise());
    if (should_pause_after_play_) {
      media_->pause();
    }
  }

  bool HasPromise() const { return !promise_.IsEmpty(); }

  ScriptPromise<IDLUndefined> GetPromise() const {
    return ScriptPromise<IDLUndefined>::FromV8Promise(
        script_state_->GetIsolate(), promise_.Get(script_state_->GetIsolate()));
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(media_);
    visitor->Trace(script_state_);
    visitor->Trace(promise_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<HTMLMediaElement> media_;
  Member<ScriptState> script_state_;
  const bool should_pause_after_play_;
  TraceWrapperV8Reference<v8::Promise> promise_;
};

enum class TestURLScheme {
  kHttp,
  kHttps,
  kFtp,
  kFile,
  kData,
  kBlob,
};

AtomicString SrcSchemeToURL(TestURLScheme scheme) {
  switch (scheme) {
    case TestURLScheme::kHttp:
      return AtomicString("http://example.com/foo.mp4");
    case TestURLScheme::kHttps:
      return AtomicString("https://example.com/foo.mp4");
    case TestURLScheme::kFtp:
      return AtomicString("ftp://example.com/foo.mp4");
    case TestURLScheme::kFile:
      return AtomicString("file:///foo/bar.mp4");
    case TestURLScheme::kData:
      return AtomicString("data:video/mp4;base64,XXXXXXX");
    case TestURLScheme::kBlob:
      return AtomicString(
          "blob:http://example.com/00000000-0000-0000-0000-000000000000");
    default:
      NOTREACHED();
  }
}

class StubMediaSourceAttachment : public MediaSourceAttachment {
 public:
  StubMediaSourceAttachment() = default;
  void Unregister() override {}
  MediaSourceTracer* StartAttachingToMediaElement(HTMLMediaElement*,
                                                  bool* success) override {
    ++start_count_;
    *success = true;
    return nullptr;
  }
  void CompleteAttachingToMediaElement(
      MediaSourceTracer* tracer,
      std::unique_ptr<WebMediaSource>) override {}
  void Close(MediaSourceTracer* tracer) override {
    ++close_count_;
    if (on_close_) {
      on_close_.Run();
    }
  }
  WebTimeRanges BufferedInternal(MediaSourceTracer* tracer) const override {
    return {};
  }
  WebTimeRanges SeekableInternal(MediaSourceTracer* tracer) const override {
    return {};
  }
  void OnTrackChanged(MediaSourceTracer* tracer, TrackBase*) override {}
  void OnElementTimeUpdate(double time) override {}
  void OnElementError() override {}
  void OnElementContextDestroyed() override {}

  void SetOnClose(base::RepeatingClosure callback) {
    on_close_ = std::move(callback);
  }
  int start_count() const { return start_count_; }
  int close_count() const { return close_count_; }

 private:
  base::RepeatingClosure on_close_;
  int start_count_ = 0;
  int close_count_ = 0;
};

class StubMediaSourceHandle final
    : public GarbageCollected<StubMediaSourceHandle>,
      public MediaSourceHandle {
 public:
  explicit StubMediaSourceHandle(
      scoped_refptr<MediaSourceAttachment> attachment,
      String blob_url =
          "blob:http://example.com/00000000-0000-0000-0000-000000000000")
      : attachment_(std::move(attachment)), blob_url_(std::move(blob_url)) {}

  scoped_refptr<MediaSourceAttachment> TakeAttachment() override {
    mark_used();
    return std::move(attachment_);
  }

  String GetInternalBlobURL() override { return blob_url_; }

  void Trace(Visitor* visitor) const override {
    MediaSourceHandle::Trace(visitor);
  }

 private:
  scoped_refptr<MediaSourceAttachment> attachment_;
  String blob_url_;
};

class ReentrantMediaControls final
    : public GarbageCollected<ReentrantMediaControls>,
      public MediaControls {
 public:
  explicit ReentrantMediaControls(HTMLMediaElement& media_element)
      : MediaControls(media_element) {}

  void SetOnNetworkStateChanged(base::RepeatingClosure callback) {
    on_network_state_changed_ = std::move(callback);
  }

  void MaybeShow() override {}
  void Hide() override {}
  void Reset() override {}
  void OnControlsListUpdated() override {}
  void OnTrackElementFailedToLoad() override {}
  void NetworkStateChanged() override {
    if (on_network_state_changed_) {
      on_network_state_changed_.Run();
    }
  }
  LayoutObject* PanelLayoutObject() override { return nullptr; }
  LayoutObject* TimelineLayoutObject() override { return nullptr; }
  LayoutObject* ButtonPanelLayoutObject() override { return nullptr; }
  LayoutObject* ContainerLayoutObject() override { return nullptr; }
  void SetTestMode(bool) override {}
  HTMLDivElement* PanelElement() override { return nullptr; }
  void OnMediaControlsEnabledChange() override {}

  void Trace(Visitor* visitor) const override { MediaControls::Trace(visitor); }

 private:
  base::RepeatingClosure on_network_state_changed_;
};

class MockWebMediaPlayer : public EmptyWebMediaPlayer {
 public:
  MOCK_METHOD0(Play, void());
  MOCK_METHOD0(UnlockBackgroundPlayback, void());
  MOCK_METHOD1(Pause, void(PauseReason));
  MOCK_METHOD1(Seek, void(double));
  MOCK_METHOD1(SetVolumeMultiplier, void(double));
  MOCK_METHOD0(OnTimeUpdate, void());
  MOCK_CONST_METHOD0(Paused, bool());
  MOCK_CONST_METHOD0(Seekable, WebTimeRanges());
  MOCK_METHOD0(OnFrozen, void());
  MOCK_CONST_METHOD0(HasAudio, bool());
  MOCK_CONST_METHOD0(HasVideo, bool());
  MOCK_CONST_METHOD0(Duration, double());
  MOCK_CONST_METHOD0(CurrentTime, double());
  MOCK_CONST_METHOD0(IsEnded, bool());
  MOCK_METHOD0(DidLoadingProgress, bool());
  MOCK_CONST_METHOD0(GetNetworkState, NetworkState());
  MOCK_CONST_METHOD0(GetReadyState, ReadyState());
  MOCK_CONST_METHOD0(WouldTaintOrigin, bool());
  MOCK_METHOD1(SetLatencyHint, void(double));
  MOCK_METHOD1(SetPreload, void(Preload));
  MOCK_METHOD1(SetWasPlayedWithUserActivationAndHighMediaEngagement,
               void(bool));
  MOCK_METHOD1(EnabledAudioTracksChanged, void(std::optional<TrackId>));
  MOCK_METHOD1(SelectedVideoTrackChanged, void(std::optional<TrackId>));
  MOCK_METHOD4(
      Load,
      WebMediaPlayer::LoadTiming(LoadType load_type,
                                 const blink::WebMediaPlayerSource& source,
                                 CorsMode cors_mode,
                                 bool is_cache_disabled));
  MOCK_CONST_METHOD0(DidLazyLoad, bool());

  MOCK_METHOD0(GetSrcAfterRedirects, GURL());

  MOCK_CONST_METHOD0(HasAvailableVideoFrame, bool());
  MOCK_CONST_METHOD0(HasReadableVideoFrame, bool());
};

class WebMediaStubLocalFrameClient : public EmptyLocalFrameClient {
 public:
  explicit WebMediaStubLocalFrameClient(std::unique_ptr<WebMediaPlayer> player)
      : player_(std::move(player)) {}

  std::unique_ptr<WebMediaPlayer> CreateWebMediaPlayer(
      HTMLMediaElement&,
      const WebMediaPlayerSource&,
      WebMediaPlayerClient* client) override {
    DCHECK(player_) << " Empty injected player - already used?";
    return std::move(player_);
  }

 private:
  std::unique_ptr<WebMediaPlayer> player_;
};

class FullscreenMockChromeClient : public EmptyChromeClient {
 public:
  // ChromeClient overrides:
  void EnterFullscreen(LocalFrame& frame,
                       const FullscreenOptions*,
                       FullscreenRequestType) override {
    Fullscreen::DidResolveEnterFullscreenRequest(*frame.GetDocument(),
                                                 true /* granted */);
  }
  void ExitFullscreen(LocalFrame& frame) override {
    Fullscreen::DidExitFullscreen(*frame.GetDocument());
  }
};

// Helper class to mock `RequestVisibility` callbacks.
class RequestVisibilityWaiter {
 public:
  RequestVisibilityWaiter() : run_loop_(std::make_unique<base::RunLoop>()) {}

  RequestVisibilityWaiter(const RequestVisibilityWaiter&) = delete;
  RequestVisibilityWaiter(RequestVisibilityWaiter&&) = delete;
  RequestVisibilityWaiter& operator=(const RequestVisibilityWaiter&) = delete;

  HTMLMediaElement::RequestVisibilityCallback VisibilityCallback() {
    // base::Unretained() is safe since no further tasks can run after
    // RunLoop::Run() returns.
    return BindOnce(&RequestVisibilityWaiter::RequestVisibility,
                    Unretained(this));
  }

  void WaitUntilDone() {
    run_loop_->Run();
    run_loop_ = std::make_unique<base::RunLoop>();
  }

  bool MeetsVisibility() { return meets_visibility_; }

 private:
  void RequestVisibility(bool meets_visibility) {
    meets_visibility_ = meets_visibility;
    run_loop_->Quit();
  }

  std::unique_ptr<base::RunLoop> run_loop_;
  bool meets_visibility_ = false;
};

// Helper class that provides an implementation of the MediaPlayerObserver mojo
// interface to allow checking that messages sent over mojo are received with
// the right values in the other end.
class TestMediaPlayerObserver final
    : public media::mojom::blink::MediaPlayerObserver {
 public:
  struct OnMetadataChangedResult {
    bool has_audio;
    bool has_video;
    media::MediaContentType media_content_type;
  };

  // Needs to be called from tests after invoking a method from the MediaPlayer
  // mojo interface, so that we have enough time to process the message.
  void WaitUntilReceivedMessage() {
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
    run_loop_.reset();
  }

  // media::mojom::blink::MediaPlayerObserver implementation.
  void OnMediaPlaying() override {
    received_media_playing_ = true;
    run_loop_->Quit();
  }

  void OnMediaPaused(bool stream_ended) override {
    received_media_paused_stream_ended_ = stream_ended;
    run_loop_->Quit();
  }

  void OnMutedStatusChanged(bool muted) override {
    received_muted_status_type_ = muted;
    run_loop_->Quit();
  }

  void OnMediaMetadataChanged(bool has_audio,
                              bool has_video,
                              media::MediaContentType content_type) override {
    // struct OnMetadataChangedResult result{has_audio, has_video,
    // content_type};
    received_metadata_changed_result_ =
        OnMetadataChangedResult{has_audio, has_video, content_type};
    run_loop_->Quit();
  }

  void OnMediaPositionStateChanged(
      ::media_session::mojom::blink::MediaPositionPtr) override {}

  void OnMediaEffectivelyFullscreenChanged(
      blink::WebFullscreenVideoStatus status) override {}

  void OnMediaSizeChanged(const gfx::Size& size) override {
    received_media_size_ = size;
    run_loop_->Quit();
  }

  void OnPictureInPictureAvailabilityChanged(bool available) override {}

  void OnAudioOutputSinkChanged(const String& hashed_device_id) override {}

  void OnUseAudioServiceChanged(bool uses_audio_service) override {
    received_uses_audio_service_ = uses_audio_service;
    run_loop_->Quit();
  }

  void OnAudioOutputSinkChangingDisabled() override {}

  void OnRemotePlaybackMetadataChange(
      media_session::mojom::blink::RemotePlaybackMetadataPtr
          remote_playback_metadata) override {
    received_remote_playback_metadata_ = std::move(remote_playback_metadata);
    run_loop_->Quit();
  }

  void OnVideoVisibilityChanged(bool meets_visibility_threshold) override {}

  void OnVideoFrameAvailabilityChanged(bool available) override {
    received_video_frame_availability_ = available;
    if (run_loop_) {
      run_loop_->Quit();
    }
  }

  void WaitForVideoFrameAvailability() {
    if (received_video_frame_availability_.has_value()) {
      return;
    }
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

  const std::optional<bool>& received_video_frame_availability() const {
    return received_video_frame_availability_;
  }

  void ClearVideoFrameAvailability() {
    received_video_frame_availability_.reset();
  }

  void OnHasHardwareSecureVideoChanged(
      bool has_hardware_secure_video) override {
    received_has_hardware_secure_video_ = has_hardware_secure_video;
    if (hardware_secure_video_run_loop_) {
      hardware_secure_video_run_loop_->Quit();
    }
  }

  void WaitForHasHardwareSecureVideo() {
    if (received_has_hardware_secure_video_.has_value()) {
      return;
    }
    hardware_secure_video_run_loop_ = std::make_unique<base::RunLoop>();
    hardware_secure_video_run_loop_->Run();
    hardware_secure_video_run_loop_.reset();
  }

  const std::optional<bool>& received_has_hardware_secure_video() const {
    return received_has_hardware_secure_video_;
  }

  void ClearHasHardwareSecureVideo() {
    received_has_hardware_secure_video_.reset();
  }

  // Getters used from HTMLMediaElementTest.
  bool received_media_playing() const { return received_media_playing_; }

  const std::optional<bool>& received_media_paused_stream_ended() const {
    return received_media_paused_stream_ended_;
  }

  const std::optional<bool>& received_muted_status() const {
    return received_muted_status_type_;
  }

  const std::optional<OnMetadataChangedResult>&
  received_metadata_changed_result() const {
    return received_metadata_changed_result_;
  }

  gfx::Size received_media_size() const { return received_media_size_; }

  bool received_use_audio_service_changed(bool uses_audio_service) const {
    return received_uses_audio_service_.value() == uses_audio_service;
  }

  bool received_remote_playback_metadata(
      media_session::mojom::blink::RemotePlaybackMetadataPtr
          remote_playback_metadata) const {
    return received_remote_playback_metadata_ == remote_playback_metadata;
  }

 private:
  std::unique_ptr<base::RunLoop> run_loop_;
  bool received_media_playing_{false};
  std::optional<bool> received_media_paused_stream_ended_;
  std::optional<bool> received_muted_status_type_;
  std::optional<OnMetadataChangedResult> received_metadata_changed_result_;
  gfx::Size received_media_size_{0, 0};
  std::optional<bool> received_uses_audio_service_;
  std::optional<bool> received_video_frame_availability_;
  std::optional<bool> received_has_hardware_secure_video_;
  std::unique_ptr<base::RunLoop> hardware_secure_video_run_loop_;
  media_session::mojom::blink::RemotePlaybackMetadataPtr
      received_remote_playback_metadata_;
};

class TestMediaPlayerHost final : public media::mojom::blink::MediaPlayerHost {
 public:
  void WaitForPlayer() { run_loop_.Run(); }

  // media::mojom::MediaPlayerHost
  void OnMediaPlayerAdded(
      mojo::PendingAssociatedRemote<media::mojom::blink::MediaPlayer>
      /*media_player*/,
      mojo::PendingAssociatedReceiver<media::mojom::blink::MediaPlayerObserver>
          media_player_observer,
      int32_t /*player_id*/) override {
    receiver_.Bind(std::move(media_player_observer));
    run_loop_.Quit();
  }

  TestMediaPlayerObserver& observer() { return observer_; }

 private:
  TestMediaPlayerObserver observer_;
  mojo::AssociatedReceiver<media::mojom::blink::MediaPlayerObserver> receiver_{
      &observer_};
  base::RunLoop run_loop_;
};

enum class MediaTestParam { kAudio, kVideo };

}  // namespace

class HTMLMediaElementTestBase : public testing::Test {
 protected:
  virtual MediaTestParam GetMediaTestParam() const = 0;
  virtual void ConfigurePage() {}

  void SetUp() override {
    // Sniff the media player pointer to facilitate mocking.
    auto mock_media_player =
        std::make_unique<testing::NiceMock<MockWebMediaPlayer>>();
    media_player_weak_ = mock_media_player->AsWeakPtr();
    media_player_ = mock_media_player.get();

    // Most tests do not care about this call, nor its return value. Those that
    // do will clear this expectation and set custom expectations/returns.
    EXPECT_CALL(*mock_media_player, Seekable())
        .WillRepeatedly(Return(WebTimeRanges()));
    EXPECT_CALL(*mock_media_player, HasAudio()).WillRepeatedly(Return(true));
    EXPECT_CALL(*mock_media_player, HasVideo()).WillRepeatedly(Return(true));
    EXPECT_CALL(*mock_media_player, Duration()).WillRepeatedly(Return(1.0));
    EXPECT_CALL(*mock_media_player, CurrentTime()).WillRepeatedly(Return(0));
    EXPECT_CALL(*mock_media_player, Load(_, _, _, _))
        .Times(AnyNumber())
        .WillRepeatedly(Return(WebMediaPlayer::LoadTiming::kImmediate));
    EXPECT_CALL(*mock_media_player, DidLazyLoad).WillRepeatedly(Return(false));
    EXPECT_CALL(*mock_media_player, WouldTaintOrigin)
        .WillRepeatedly(Return(true));
    EXPECT_CALL(*mock_media_player, GetNetworkState)
        .WillRepeatedly(Return(WebMediaPlayer::kNetworkStateIdle));
    EXPECT_CALL(*mock_media_player, SetLatencyHint(_)).Times(AnyNumber());

    chrome_client_ = MakeGarbageCollected<FullscreenMockChromeClient>();
    dummy_page_holder_ = std::make_unique<DummyPageHolder>(
        gfx::Size(), chrome_client_,
        MakeGarbageCollected<WebMediaStubLocalFrameClient>(
            std::move(mock_media_player)));
    ConfigurePage();

    if (GetMediaTestParam() == MediaTestParam::kAudio) {
      media_ = MakeGarbageCollected<HTMLAudioElement>(
          dummy_page_holder_->GetDocument());
    } else {
      media_ = MakeGarbageCollected<HTMLVideoElement>(
          dummy_page_holder_->GetDocument());
    }

    media_->SetMediaPlayerHostForTesting(
        media_player_host_receiver_.BindNewEndpointAndPassDedicatedRemote());

    UpdateLifecyclePhases();
  }

  void UpdateLifecyclePhases() {
    dummy_page_holder_->GetFrameView().UpdateAllLifecyclePhasesForTest();
  }

  void WaitForPlayer() {
    Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
    Media()->Play();
    media_player_host_.WaitForPlayer();
  }

  HTMLMediaElement* Media() const { return media_.Get(); }
  void SetCurrentSrc(const AtomicString& src) {
    KURL url(src);
    Media()->current_src_.SetSource(
        url, HTMLMediaElement::SourceMetadata::SourceVisibility::kVisibleToApp);
  }

  MockWebMediaPlayer* MockMediaPlayer() { return media_player_; }

  bool WasAutoplayInitiated() { return Media()->WasAutoplayInitiated(); }

  bool WasAlwaysMuted() { return Media()->WasAlwaysMuted(); }

  bool HasAutoplayIntersectionObserver() const {
    return !!Media()->autoplay_policy_->autoplay_intersection_observer_;
  }

  void UpdateAutoplayVisibility(bool visible) {
    Media()->autoplay_policy_->UpdateAutoplayMutedWhenVisible(visible);
  }

  void QueueInvisibleAutoplayIntersection() {
    std::optional<IntersectionGeometry::RootGeometry> root_geometry;
    IntersectionGeometry geometry(nullptr, *Media(), {}, {0}, {}, {}, {},
                                  root_geometry);
    auto* entry =
        MakeGarbageCollected<IntersectionObserverEntry>(geometry, 0, Media());
    ASSERT_EQ(0, entry->intersectionRatio());
    Media()->autoplay_policy_->OnIntersectionChangedForAutoplay({entry});
  }

  void PrepareMutedAttributeAutoplay(AutoplayPolicy::Type policy) {
    Media()->GetDocument().GetSettings()->SetAutoplayPolicy(policy);
    Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
        true);
    Media()->setMuted(true);
    Media()->SetBooleanAttribute(html_names::kPlaysinlineAttr, true);
    Media()->SetBooleanAttribute(html_names::kAutoplayAttr, true);
    Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
    test::RunPendingTasks();
    SetReadyState(HTMLMediaElement::kHaveEnoughData);
    test::RunPendingTasks();
    ASSERT_TRUE(HasAutoplayIntersectionObserver());
    ASSERT_TRUE(Media()->paused());
  }

  bool CouldPlayIfEnoughData() { return Media()->CouldPlayIfEnoughData(); }

  bool PotentiallyPlaying() { return Media()->PotentiallyPlaying(); }

  bool ShouldDelayLoadEvent() { return Media()->should_delay_load_event_; }

  void PerformMicrotaskCheckpoint() {
    Media()
        ->GetDocument()
        .GetAgent()
        .event_loop()
        ->PerformMicrotaskCheckpoint();
  }

  void SetNetworkState(WebMediaPlayer::NetworkState state) {
    Media()->SetNetworkState(state);
  }

  void NetworkStateChanged() { Media()->NetworkStateChanged(); }

  void SetReadyState(HTMLMediaElement::ReadyState state) {
    Media()->SetReadyState(state);
  }

  void ReadyStateChanged() { Media()->ReadyStateChanged(); }

  TestMediaPlayerObserver& media_player_observer() {
    return media_player_host_.observer();
  }

  bool MediaIsPlaying() const { return Media()->playing_; }

  void ResetWebMediaPlayer() const { Media()->web_media_player_.reset(); }

  void MediaContextLifecycleStateChanged(
      mojom::blink::FrameLifecycleState state) {
    Media()->ContextLifecycleStateChanged(state);
  }

  bool MediaShouldBeOpaque() const { return Media()->MediaShouldBeOpaque(); }

  void MediaLoadingFailed(WebMediaPlayer::NetworkState error,
                          const String& message) {
    Media()->MediaLoadingFailed(error, message);
  }

  void SetError(MediaError* err) { Media()->MediaEngineError(err); }

  void SimulateHighMediaEngagement() {
    Media()->GetDocument().GetPage()->AddAutoplayFlags(
        mojom::blink::kAutoplayFlagHighMediaEngagement);
  }

  bool HasLazyLoadObserver() const {
    return !!Media()->player_lazy_load_intersection_observer_;
  }

  void SetLazyMediaLoadStateToFullMediaForTesting() {
    Media()->lazy_media_load_state_ =
        decltype(Media()->lazy_media_load_state_)::kFullMedia;
  }

  void SetLazyMediaLoadStateToDeferredForTesting() {
    Media()->lazy_media_load_state_ =
        decltype(Media()->lazy_media_load_state_)::kDeferred;
  }

  bool IsLazyMediaLoadStateNoneForTesting() const {
    return Media()->lazy_media_load_state_ ==
           decltype(Media()->lazy_media_load_state_)::kNone;
  }

  bool ControlsVisible() const { return Media()->ShouldShowControls(); }

  bool MediaShouldShowAllControls() const {
    return Media()->ShouldShowAllControls();
  }

  ExecutionContext* GetExecutionContext() const {
    return dummy_page_holder_->GetFrame().DomWindow();
  }

  LocalDOMWindow* GetDomWindow() const {
    return dummy_page_holder_->GetFrame().DomWindow();
  }

  void TimeChanged() { Media()->TimeChanged(); }

  void ContextDestroyed() { Media()->ContextDestroyed(); }

  void OnFrameHidden() { Media()->OnFrameHidden(); }

  void OnFrameShown() { Media()->OnFrameShown(); }

  void ResetFrameVisibility() { Media()->is_frame_hidden_.reset(); }

  bool CanPlayWhileHidden() const { return Media()->CanPlayWhileHidden(); }

  MediaVideoVisibilityTracker* VideoVisibilityTracker() {
    auto* video = DynamicTo<HTMLVideoElement>(Media());
    return video ? video->visibility_tracker_for_tests() : nullptr;
  }

  MediaVideoVisibilityTracker::TrackerAttachedToDocument
  VideoVisibilityTrackerAttachedToDocument(HTMLVideoElement* video) const {
    DCHECK(video->visibility_tracker_for_tests());
    return video->visibility_tracker_for_tests()->tracker_attached_to_document_;
  }

  void RequestVisibility(HTMLMediaElement::RequestVisibilityCallback
                             request_visibility_callback) const {
    Media()->RequestVisibility(std::move(request_visibility_callback));
  }

  void ClearMediaPlayer() { Media()->ClearMediaPlayer(); }

  bool TextTracksAreReady() const { return Media()->TextTracksAreReady(); }

  bool PendingTextTracksContains(const TextTrack* track) const {
    return Media()->text_tracks_when_resource_selection_began_.Contains(track);
  }

  size_t PendingTextTracksCount(const TextTrack* track) const {
    size_t count = 0;
    for (const auto& t : Media()->text_tracks_when_resource_selection_began_) {
      if (t == track) {
        ++count;
      }
    }
    return count;
  }

  void AddPendingTextTracksFromCurrentList() {
    Media()->AddPendingTextTracksFromCurrentList();
  }

  void FinishParsingChildren() { Media()->FinishParsingChildren(); }

  void SetPreviousProgressTime() {
    Media()->previous_progress_time_ = base::ElapsedTimer();
  }

  void CallProgressEventTimerFired() { Media()->ProgressEventTimerFired(); }

  void SetMediaSourceAttachment(
      scoped_refptr<MediaSourceAttachment> attachment) {
    Media()->media_source_attachment_ = std::move(attachment);
  }

  void SetMediaControlsForTesting(MediaControls* controls) {
    Media()->media_controls_ = controls;
  }

  void CallLoadResourceForTesting(const WebMediaPlayerSource& source,
                                  const String& content_type) {
    Media()->LoadResource(source, content_type);
  }

  void CallMediaSourceOpenedForTesting(
      std::unique_ptr<WebMediaSource> web_media_source) {
    Media()->MediaSourceOpened(std::move(web_media_source));
  }

  void TearDown() override { SetMediaControlsForTesting(nullptr); }

  void WrapAudioSourceProviderForTesting(
      scoped_refptr<WebAudioSourceProviderImpl> provider) {
    Media()->audio_source_provider_.Wrap(std::move(provider));
  }

 protected:
  KURL SelectNextSourceChild(String* content_type,
                             HTMLMediaElement::InvalidURLAction action) {
    return Media()->SelectNextSourceChild(content_type, action);
  }

  // Helpers to call MediaPlayerObserver mojo methods and check their results.
  void NotifyMediaPlaying() {
    media_->DidPlayerStartPlaying();
    media_player_observer().WaitUntilReceivedMessage();
  }

  bool ReceivedMessageMediaPlaying() {
    return media_player_observer().received_media_playing();
  }

  void NotifyMediaPaused(bool stream_ended) {
    media_->DidPlayerPaused(stream_ended);
    media_player_observer().WaitUntilReceivedMessage();
  }

  bool ReceivedMessageMediaPaused(bool stream_ended) {
    return media_player_observer().received_media_paused_stream_ended() ==
           stream_ended;
  }

  void NotifyMutedStatusChange(bool muted) {
    media_->DidPlayerMutedStatusChange(muted);
    media_player_observer().WaitUntilReceivedMessage();
  }

  void NotifyCdmAttached(const media::CdmConfig& cdm_config) {
    media_->OnCdmAttached(cdm_config);
  }

  bool ReceivedMessageMutedStatusChange(bool muted) {
    return media_player_observer().received_muted_status() == muted;
  }

  void NotifyMediaMetadataChanged(bool has_audio,
                                  bool has_video,
                                  media::AudioCodec audio_codec,
                                  media::VideoCodec video_codec,
                                  media::MediaContentType media_content_type,
                                  bool is_encrypted_media) {
    media_->DidMediaMetadataChange(has_audio, has_video, audio_codec,
                                   video_codec, media_content_type,
                                   is_encrypted_media);
    media_player_observer().WaitUntilReceivedMessage();
    // wait for OnRemotePlaybackMetadataChange() to be called.
      media_player_observer().WaitUntilReceivedMessage();
  }

  bool ReceivedMessageMediaMetadataChanged(
      bool has_audio,
      bool has_video,
      media::MediaContentType media_content_type) {
    const auto& result =
        media_player_observer().received_metadata_changed_result();
    return result->has_audio == has_audio && result->has_video == has_video &&
           result->media_content_type == media_content_type;
  }

  void NotifyMediaSizeChange(const gfx::Size& size) {
    media_->DidPlayerSizeChange(size);
    media_player_observer().WaitUntilReceivedMessage();
  }

  bool ReceivedMessageMediaSizeChange(const gfx::Size& size) {
    return media_player_observer().received_media_size() == size;
  }

  void NotifyUseAudioServiceChanged(bool uses_audio_service) {
    media_->DidUseAudioServiceChange(uses_audio_service);
    media_player_observer().WaitUntilReceivedMessage();
  }

  bool ReceivedMessageUseAudioServiceChanged(bool uses_audio_service) {
    return media_player_observer().received_use_audio_service_changed(
        uses_audio_service);
  }

  void NotifyRemotePlaybackDisabled(bool is_remote_playback_disabled) {
    media_->OnRemotePlaybackDisabled(is_remote_playback_disabled);
    media_player_observer().WaitUntilReceivedMessage();
  }

  bool ReceivedRemotePlaybackMetadataChange(
      media_session::mojom::blink::RemotePlaybackMetadataPtr
          remote_playback_metadata) {
    return media_player_observer().received_remote_playback_metadata(
        std::move(remote_playback_metadata));
  }

  bool WasPlayerDestroyed() const { return !media_player_weak_; }

  // Create a dummy page holder with the given security origin. If
  // `with_mock_player` is true, the page is wired up with a fresh
  // MockWebMediaPlayer so the load algorithm can complete after the element is
  // moved into this page; otherwise the page has no injected player and any
  // attempt to create one will DCHECK.
  std::unique_ptr<DummyPageHolder> CreatePageWithSecurityOrigin(
      const char* origin,
      bool is_picture_in_picture,
      bool with_mock_player = false) {
    // Make another document with the same security origin.
    std::unique_ptr<WebMediaPlayer> player;
    if (with_mock_player) {
      auto mock_player =
          std::make_unique<testing::NiceMock<MockWebMediaPlayer>>();
      EXPECT_CALL(*mock_player, Seekable())
          .WillRepeatedly(Return(WebTimeRanges()));
      EXPECT_CALL(*mock_player, HasAudio()).WillRepeatedly(Return(true));
      EXPECT_CALL(*mock_player, HasVideo()).WillRepeatedly(Return(true));
      EXPECT_CALL(*mock_player, Duration()).WillRepeatedly(Return(1.0));
      EXPECT_CALL(*mock_player, CurrentTime()).WillRepeatedly(Return(0));
      EXPECT_CALL(*mock_player, Load(_, _, _, _))
          .Times(AnyNumber())
          .WillRepeatedly(Return(WebMediaPlayer::LoadTiming::kImmediate));
      EXPECT_CALL(*mock_player, DidLazyLoad).WillRepeatedly(Return(false));
      EXPECT_CALL(*mock_player, WouldTaintOrigin).WillRepeatedly(Return(true));
      EXPECT_CALL(*mock_player, GetNetworkState)
          .WillRepeatedly(Return(WebMediaPlayer::kNetworkStateIdle));
      EXPECT_CALL(*mock_player, SetLatencyHint(_)).Times(AnyNumber());
      player = std::move(mock_player);
    }

    auto dummy_page_holder = std::make_unique<DummyPageHolder>(
        gfx::Size(), nullptr,
        MakeGarbageCollected<WebMediaStubLocalFrameClient>(std::move(player)));
    Document& document = dummy_page_holder->GetDocument();
    document.domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
        SecurityOrigin::CreateFromString(origin));
    document.domWindow()->set_is_picture_in_picture_window_for_testing(
        is_picture_in_picture);

    return dummy_page_holder;
  }

  // Set the security origin of our window.
  void SetSecurityOrigin(const char* origin) {
    Media()
        ->GetDocument()
        .domWindow()
        ->GetSecurityContext()
        .SetSecurityOriginForTesting(SecurityOrigin::CreateFromString(origin));
  }

  // Move Media() from a document in `old_origin` to  one in `new_origin`, and
  // expect that `should_destroy` matches whether the player is destroyed.  If
  // the player should not be destroyed, then we also move it back to the
  // original document and verify that it works in both directions.
  void MoveElementAndTestPlayerDestruction(
      const char* old_origin,
      const char* new_origin,
      bool should_destroy,
      bool is_new_document_picture_in_picture,
      bool is_old_document_picture_in_picture,
      bool is_new_document_opener,
      bool is_old_document_opener) {
    // The two documents cannot both be opener.
    EXPECT_FALSE(is_new_document_opener && is_old_document_opener);

    SetSecurityOrigin(old_origin);
    WaitForPlayer();
    // Player should not be destroyed yet.
    EXPECT_FALSE(WasPlayerDestroyed());

    auto& original_document = Media()->GetDocument();
    if (is_old_document_picture_in_picture) {
      original_document.domWindow()
          ->set_is_picture_in_picture_window_for_testing(
              is_old_document_picture_in_picture);
    }

    // Make another document with the correct security origin.
    auto new_dummy_page_holder = CreatePageWithSecurityOrigin(
        new_origin, is_new_document_picture_in_picture);
    Document& new_document = new_dummy_page_holder->GetDocument();

    if (is_old_document_opener) {
      if (is_new_document_picture_in_picture) {
        test::SetDocumentPictureInPictureOwnerForTesting(
            new_document, original_document.domWindow());
      } else {
        new_document.GetFrame()->SetOpener(original_document.GetFrame());
      }
    } else if (is_new_document_opener) {
      if (is_old_document_picture_in_picture) {
        test::SetDocumentPictureInPictureOwnerForTesting(
            original_document, new_document.domWindow());
      } else {
        original_document.GetFrame()->SetOpener(new_document.GetFrame());
      }
    }

    // Move the element.
    new_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
    EXPECT_EQ(should_destroy, WasPlayerDestroyed());

    // If the player should be destroyed, then that's everything.
    if (should_destroy)
      return;

    // The move should always work in zero or two directions, so move it back
    // and make sure that the player is retained.
    original_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
    EXPECT_FALSE(WasPlayerDestroyed());
  }

  HTMLMediaElement* CreateMediaElement(Document& document) {
    if (GetMediaTestParam() == MediaTestParam::kAudio) {
      return MakeGarbageCollected<HTMLAudioElement>(document);
    }
    return MakeGarbageCollected<HTMLVideoElement>(document);
  }

  std::unique_ptr<DummyPageHolder> CreatePictureInPicturePage(
      const char* origin,
      LocalDOMWindow* owner,
      bool with_mock_player = false) {
    auto holder = CreatePageWithSecurityOrigin(
        origin, /*is_picture_in_picture=*/true, with_mock_player);
    test::SetDocumentPictureInPictureOwnerForTesting(holder->GetDocument(),
                                                     owner);
    return holder;
  }

  bool HasEventListenerRegistered(EventTarget& target,
                                  const AtomicString& event_type,
                                  const EventListener* listener) const {
    EventListenerVector* listeners = target.GetEventListeners(event_type);
    if (!listeners) {
      return false;
    }

    for (const auto& registered_listener : *listeners) {
      if (registered_listener->Callback() == listener) {
        return true;
      }
    }

    return false;
  }

  void SimulateEnterFullscreen(Element* element) {
    {
      LocalFrame::NotifyUserActivation(
          element->GetDocument().GetFrame(),
          mojom::UserActivationNotificationType::kTest);
      Fullscreen::RequestFullscreen(*element);
    }
    test::RunPendingTasks();
    UpdateLifecyclePhases();

    if (auto* video = DynamicTo<HTMLVideoElement>(element); video) {
      video->DidEnterFullscreen();
      EXPECT_TRUE(video->IsFullscreen());
    }

    element->GetDocument().DispatchEvent(
        *Event::Create(event_type_names::kFullscreenchange));
    EXPECT_EQ(element,
              Fullscreen::FullscreenElementFrom(element->GetDocument()));
  }

  void SimulateExitFullscreen(Element* element) {
    Fullscreen::FullyExitFullscreen(element->GetDocument());

    if (auto* video = DynamicTo<HTMLVideoElement>(element); video) {
      video->DidExitFullscreen();
      EXPECT_FALSE(video->IsFullscreen());
    }

    element->GetDocument().DispatchEvent(
        *Event::Create(event_type_names::kFullscreenchange));
    EXPECT_EQ(nullptr,
              Fullscreen::FullscreenElementFrom(element->GetDocument()));
  }

  test::TaskEnvironment task_environment_;
  CSSDefaultStyleSheets::TestingScope ua_style_sheets_scope_;
  std::unique_ptr<DummyPageHolder> dummy_page_holder_;

 private:
  Persistent<HTMLMediaElement> media_;
  Persistent<FullscreenMockChromeClient> chrome_client_;

  // Owned by WebMediaStubLocalFrameClient.
  raw_ptr<MockWebMediaPlayer, DanglingUntriaged> media_player_;
  base::WeakPtr<WebMediaPlayer> media_player_weak_;

  TestMediaPlayerHost media_player_host_;
  mojo::AssociatedReceiver<media::mojom::blink::MediaPlayerHost>
      media_player_host_receiver_{&media_player_host_};
};

class HTMLMediaElementTest
    : public HTMLMediaElementTestBase,
      public testing::WithParamInterface<MediaTestParam> {
 protected:
  MediaTestParam GetMediaTestParam() const override { return GetParam(); }
};

class HTMLVideoElementAutoplayTest : public HTMLMediaElementTestBase {
 protected:
  MediaTestParam GetMediaTestParam() const override {
    return MediaTestParam::kVideo;
  }
};

class HTMLMediaElementPrerenderTest : public HTMLMediaElementTest {
 protected:
  void ConfigurePage() override {
    auto& page = dummy_page_holder_->GetPage();
    page.SetIsPrerendering(true);
    dummy_page_holder_->GetFrame().Loader().CommitNavigation(
        WebNavigationParams::CreateWithEmptyHTMLForTesting(
            KURL("https://example.com")),
        /*extra_data=*/nullptr);
    page.GetSettings().SetAutoplayPolicy(
        AutoplayPolicy::Type::kNoUserGestureRequired);
    page.SetInitialAutoplayRestrictionForTesting(true);
  }

  ScriptState* GetScriptState() {
    return ToScriptStateForMainWorld(GetDomWindow()->GetFrame());
  }

  ScriptPromise<IDLUndefined> PlayForBindings() {
    auto promise = Media()->playForBindings(GetScriptState());
    promise.MarkAsSilent();
    return promise;
  }

  void ActivatePage(DummyPageHolder& holder, bool release) {
    if (release) {
      holder.GetPage().SetInitialAutoplayRestrictionForTesting(false);
    }
    holder.GetPage().SetIsPrerendering(false);
    auto params = mojom::blink::PrerenderPageActivationParams::New();
    params->activation_start = base::TimeTicks::Now();
    holder.GetDocument().ActivateForPrerendering(
        *params, holder.GetPage().ShouldPauseJavaScriptExecutionOnPrerender());
  }

  void Activate(bool release) { ActivatePage(*dummy_page_holder_, release); }

  std::unique_ptr<DummyPageHolder> CreatePage(bool prerendering,
                                              bool restricted) {
    auto holder = std::make_unique<DummyPageHolder>();
    if (prerendering) {
      holder->GetPage().SetIsPrerendering(true);
      holder->GetFrame().Loader().CommitNavigation(
          WebNavigationParams::CreateWithEmptyHTMLForTesting(
              KURL("https://example.com/other")),
          /*extra_data=*/nullptr);
    }
    holder->GetPage().GetSettings().SetAutoplayPolicy(
        AutoplayPolicy::Type::kNoUserGestureRequired);
    holder->GetPage().SetInitialAutoplayRestrictionForTesting(restricted);
    return holder;
  }

  void AllowPlaybackToComplete() {
    test::RunPendingTasks();
    SetReadyState(HTMLMediaElement::kHaveEnoughData);
    test::RunPendingTasks();
    PerformMicrotaskCheckpoint();
  }

  void SetRequireFrameVisibilityPolicy(Document& document) {
    auto* context = document.GetExecutionContext();
    context->GetSecurityContext().SetPermissionsPolicy(
        network::PermissionsPolicy::CreateFromParentPolicy(
            nullptr,
            {network::ParsedPermissionsPolicyDeclaration(
                network::mojom::PermissionsPolicyFeature::
                    kMediaPlaybackWhileNotVisible)},
            {}, context->GetSecurityOrigin()->ToUrlOrigin()));
  }

  void RequireFrameVisibility() {
    SetRequireFrameVisibilityPolicy(Media()->GetDocument());
    ASSERT_FALSE(CanPlayWhileHidden());
    ResetFrameVisibility();
  }

  void VerifyUnsupportedSourceAtActivation(bool release,
                                           const char* expected_error) {
    ScriptState::Scope scope(GetScriptState());
    Media()->SetSrc(g_empty_atom);
    auto promise = PlayForBindings();
    test::RunPendingTasks();
    ASSERT_TRUE(Media()->error());
    ASSERT_EQ(MediaError::kMediaErrSrcNotSupported, Media()->error()->code());
    EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());

    Activate(release);
    test::RunPendingTasks();
    ExpectRejection(promise, expected_error);
  }

  void ExpectRejection(const ScriptPromise<IDLUndefined>& promise,
                       const char* name,
                       const char* message_substring = nullptr) {
    ASSERT_EQ(v8::Promise::kRejected, promise.V8Promise()->State());
    auto result = promise.V8Promise()->Result().As<v8::Object>();
    auto exception_name =
        result
            ->Get(GetScriptState()->GetContext(),
                  V8String(GetScriptState()->GetIsolate(), "name"))
            .ToLocalChecked();
    EXPECT_EQ(String(name), ToCoreString(GetScriptState()->GetIsolate(),
                                         exception_name.As<v8::String>()));
    if (message_substring) {
      auto exception_message =
          result
              ->Get(GetScriptState()->GetContext(),
                    V8String(GetScriptState()->GetIsolate(), "message"))
              .ToLocalChecked();
      EXPECT_THAT(ToCoreString(GetScriptState()->GetIsolate(),
                               exception_message.As<v8::String>())
                      .Utf8(),
                  testing::HasSubstr(message_substring));
    }
  }
};

INSTANTIATE_TEST_SUITE_P(Audio,
                         HTMLMediaElementTest,
                         testing::Values(MediaTestParam::kAudio));
INSTANTIATE_TEST_SUITE_P(Video,
                         HTMLMediaElementTest,
                         testing::Values(MediaTestParam::kVideo));
INSTANTIATE_TEST_SUITE_P(All,
                         HTMLMediaElementPrerenderTest,
                         testing::Values(MediaTestParam::kAudio,
                                         MediaTestParam::kVideo));

TEST_P(HTMLMediaElementPrerenderTest, OriginalPlayUsesPolicyAtActivation) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto first = PlayForBindings();
  auto second = PlayForBindings();
  test::RunPendingTasks();
  EXPECT_EQ(v8::Promise::kPending, first.V8Promise()->State());
  EXPECT_EQ(v8::Promise::kPending, second.V8Promise()->State());
  EXPECT_TRUE(Media()->paused());

  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  auto third = PlayForBindings();
  test::RunPendingTasks();
  EXPECT_EQ(v8::Promise::kPending, first.V8Promise()->State());
  EXPECT_EQ(v8::Promise::kPending, third.V8Promise()->State());
  EXPECT_TRUE(Media()->paused());
  Activate(/*release=*/false);
  AllowPlaybackToComplete();
  EXPECT_FALSE(Media()->paused());
  EXPECT_EQ(v8::Promise::kFulfilled, first.V8Promise()->State());
  EXPECT_EQ(v8::Promise::kFulfilled, second.V8Promise()->State());
  EXPECT_EQ(v8::Promise::kFulfilled, third.V8Promise()->State());
}

TEST_P(HTMLMediaElementPrerenderTest, UnrestrictedPrerenderDoesNotDeferPlay) {
  ScriptState::Scope scope(GetScriptState());
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto promise = PlayForBindings();
  EXPECT_FALSE(Media()->paused());
  Activate(/*release=*/false);
  AllowPlaybackToComplete();
  EXPECT_EQ(v8::Promise::kFulfilled, promise.V8Promise()->State());
}

TEST_P(HTMLMediaElementPrerenderTest, RestrictedActivationRejectsWithoutRetry) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto promise = PlayForBindings();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  Activate(/*release=*/false);
  ExpectRejection(promise, "NotAllowedError");
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  AllowPlaybackToComplete();
  EXPECT_TRUE(Media()->paused());
  ExpectRejection(promise, "NotAllowedError");
}

TEST_P(HTMLMediaElementPrerenderTest, ReleasedActivationPreservesNormalPolicy) {
  ScriptState::Scope scope(GetScriptState());
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  auto promise = PlayForBindings();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  Activate(/*release=*/true);
  ExpectRejection(promise, "NotAllowedError");
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest, UnmutingBeforeActivationDoesNotLosePlay) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->setMuted(true);
  auto promise = PlayForBindings();
  Media()->setMuted(false);
  test::RunPendingTasks();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  Activate(/*release=*/true);
  AllowPlaybackToComplete();
  EXPECT_FALSE(Media()->paused());
  EXPECT_EQ(v8::Promise::kFulfilled, promise.V8Promise()->State());
}

TEST_P(HTMLMediaElementPrerenderTest, MutingBeforeActivationUsesCurrentPolicy) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto promise = PlayForBindings();
  Media()->setMuted(true);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  Activate(/*release=*/false);
  AllowPlaybackToComplete();
  if (GetParam() == MediaTestParam::kVideo) {
    EXPECT_EQ(v8::Promise::kFulfilled, promise.V8Promise()->State());
    EXPECT_FALSE(Media()->paused());
  } else {
    ExpectRejection(promise, "NotAllowedError");
    EXPECT_TRUE(Media()->paused());
  }
}

TEST_P(HTMLMediaElementPrerenderTest, PauseCancelsDeferredPlay) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto promise = PlayForBindings();
  Media()->pause();
  test::RunPendingTasks();
  ExpectRejection(promise, "AbortError");
  Activate(/*release=*/true);
  AllowPlaybackToComplete();
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest, LoadAndSourceChangeCancelDeferredPlay) {
  ScriptState::Scope scope(GetScriptState());
  auto first = PlayForBindings();
  Media()->load();
  ExpectRejection(first, "AbortError");
  auto second = PlayForBindings();
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  ExpectRejection(second, "AbortError");
  Activate(/*release=*/true);
  AllowPlaybackToComplete();
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest,
       PauseAndReleaseDoesNotDeferSubsequentPlay) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto first = PlayForBindings();
  Media()->pause();
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  auto second = PlayForBindings();
  EXPECT_FALSE(Media()->paused());
  AllowPlaybackToComplete();
  ExpectRejection(first, "AbortError");
  EXPECT_EQ(v8::Promise::kFulfilled, second.V8Promise()->State());
}

TEST_P(HTMLMediaElementPrerenderTest,
       UnrestrictedPrerenderVisibilityDeferralResolvesOnFrameShown) {
  ScriptState::Scope scope(GetScriptState());
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  ASSERT_NO_FATAL_FAILURE(RequireFrameVisibility());
  auto first = PlayForBindings();
  auto second = PlayForBindings();
  EXPECT_EQ(v8::Promise::kPending, first.V8Promise()->State());
  EXPECT_EQ(v8::Promise::kPending, second.V8Promise()->State());
  EXPECT_TRUE(Media()->paused());
  OnFrameShown();
  EXPECT_FALSE(Media()->paused());
  AllowPlaybackToComplete();
  EXPECT_EQ(v8::Promise::kFulfilled, first.V8Promise()->State());
  EXPECT_EQ(v8::Promise::kFulfilled, second.V8Promise()->State());
}

TEST_P(HTMLMediaElementPrerenderTest,
       PlayInPrerenderingChangeStaysQueuedBehindDeferredPlay) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto first = PlayForBindings();
  auto* listener = MakeGarbageCollected<PlayOnPrerenderActivation>(
      Media(), GetScriptState(), /*should_pause_after_play=*/false);
  Media()->GetDocument().addEventListener(event_type_names::kPrerenderingchange,
                                          listener);
  Activate(/*release=*/false);
  AllowPlaybackToComplete();
  ASSERT_TRUE(listener->HasPromise());
  ExpectRejection(first, "NotAllowedError");
  ExpectRejection(listener->GetPromise(), "NotAllowedError");
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest,
       PlayAndPauseInPrerenderingChangeCancelsBoth) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto first = PlayForBindings();
  auto* listener = MakeGarbageCollected<PlayOnPrerenderActivation>(
      Media(), GetScriptState(), /*should_pause_after_play=*/true);
  Media()->GetDocument().addEventListener(event_type_names::kPrerenderingchange,
                                          listener);
  Activate(/*release=*/true);
  AllowPlaybackToComplete();
  ASSERT_TRUE(listener->HasPromise());
  ExpectRejection(first, "AbortError");
  ExpectRejection(listener->GetPromise(), "AbortError");
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest,
       DeferredPlayRejectionPreservesScheduledPauseRejection) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto first = PlayForBindings();
  Media()->pause();
  auto second = PlayForBindings();
  Activate(/*release=*/false);
  test::RunPendingTasks();
  ExpectRejection(first, "AbortError", "pause()");
  ExpectRejection(second, "NotAllowedError");
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest,
       CrossDocumentAppendPreservesScheduledPauseRejection) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  auto first = PlayForBindings();
  Media()->pause();
  auto second = PlayForBindings();
  auto new_page = std::make_unique<DummyPageHolder>();
  new_page->GetDocument().body()->AppendChild(Media());
  test::RunPendingTasks();
  ExpectRejection(first, "AbortError", "pause()");
  ExpectRejection(second, "AbortError", "new load request");
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest,
       RepeatedPlayPauseBeforeActivationProcessesLatestPlay) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  auto first = PlayForBindings();
  Media()->pause();
  auto second = PlayForBindings();
  Media()->pause();
  auto third = PlayForBindings();
  Activate(/*release=*/true);
  AllowPlaybackToComplete();
  ExpectRejection(first, "AbortError");
  ExpectRejection(second, "AbortError");
  EXPECT_EQ(v8::Promise::kFulfilled, third.V8Promise()->State());
  EXPECT_FALSE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest, VisibilityDoesNotEndPrerenderDeferral) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  ASSERT_NO_FATAL_FAILURE(RequireFrameVisibility());
  auto promise = PlayForBindings();
  OnFrameShown();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  EXPECT_TRUE(Media()->paused());
  Activate(/*release=*/true);
  AllowPlaybackToComplete();
  EXPECT_EQ(v8::Promise::kFulfilled, promise.V8Promise()->State());
}

TEST_P(HTMLMediaElementPrerenderTest, ActivationWaitsForRequiredVisibility) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  ASSERT_NO_FATAL_FAILURE(RequireFrameVisibility());
  auto promise = PlayForBindings();
  Activate(/*release=*/true);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  EXPECT_TRUE(Media()->paused());
  OnFrameShown();
  AllowPlaybackToComplete();
  EXPECT_EQ(v8::Promise::kFulfilled, promise.V8Promise()->State());
}

TEST_P(HTMLMediaElementPrerenderTest,
       RestrictedActivationDefersUntilVisibilityIsKnown) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  ASSERT_NO_FATAL_FAILURE(RequireFrameVisibility());
  auto promise = PlayForBindings();
  Activate(/*release=*/false);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  OnFrameShown();
  ExpectRejection(promise, "NotAllowedError");
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest, PauseWhileAwaitingVisibilityCancelsPlay) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  ASSERT_NO_FATAL_FAILURE(RequireFrameVisibility());
  auto promise = PlayForBindings();
  Activate(/*release=*/true);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  Media()->pause();
  OnFrameShown();
  AllowPlaybackToComplete();
  ExpectRejection(promise, "AbortError");
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest, HiddenAtActivationUsesVisibilityPolicy) {
  ScriptState::Scope scope(GetScriptState());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  ASSERT_NO_FATAL_FAILURE(RequireFrameVisibility());
  auto promise = PlayForBindings();
  OnFrameHidden();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  Activate(/*release=*/true);
  ExpectRejection(promise, "NotAllowedError");
  OnFrameShown();
  AllowPlaybackToComplete();
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest, DocumentMoveDoesNotUseOldActivation) {
  ScriptState::Scope scope(GetScriptState());
  auto promise = PlayForBindings();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  auto new_page = CreatePage(/*prerendering=*/false, /*restricted=*/true);
  new_page->GetDocument().adoptNode(Media(), ASSERT_NO_EXCEPTION);
  test::RunPendingTasks();
  ExpectRejection(promise, "NotAllowedError");
  Activate(/*release=*/true);
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementPrerenderTest, DocumentMoveWaitsForNewPrerender) {
  ScriptState::Scope scope(GetScriptState());
  auto promise = PlayForBindings();
  auto new_page = CreatePage(/*prerendering=*/true, /*restricted=*/true);
  new_page->GetDocument().adoptNode(Media(), ASSERT_NO_EXCEPTION);
  Activate(/*release=*/false);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  EXPECT_TRUE(Media()->paused());
  ActivatePage(*new_page, /*release=*/true);
  EXPECT_FALSE(Media()->paused());
  Media()->pause();
}

TEST_P(HTMLMediaElementPrerenderTest,
       DocumentMoveToUnrestrictedPrerenderDoesNotWait) {
  ScriptState::Scope scope(GetScriptState());
  auto promise = PlayForBindings();
  auto new_page = CreatePage(/*prerendering=*/true, /*restricted=*/false);
  new_page->GetDocument().adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  EXPECT_FALSE(Media()->paused());
  Media()->pause();
}

TEST_P(HTMLMediaElementPrerenderTest,
       DocumentMoveToVisibleDocWithVisibilityPolicyPlays) {
  ScriptState::Scope scope(GetScriptState());
  OnFrameHidden();
  auto promise = PlayForBindings();
  auto new_page = CreatePage(/*prerendering=*/false, /*restricted=*/false);
  SetRequireFrameVisibilityPolicy(new_page->GetDocument());
  new_page->GetFrame().OnFrameVisibilityChangedForMediaPlayback(
      /*is_hidden=*/false);
  new_page->GetDocument().body()->AppendChild(Media());
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  EXPECT_FALSE(Media()->paused());
  Media()->pause();
}

TEST_P(HTMLMediaElementPrerenderTest, ContextDestructionDiscardsDeferredPlay) {
  {
    ScriptState::Scope scope(GetScriptState());
    auto promise = PlayForBindings();
    EXPECT_TRUE(Media()->HasPendingActivity());
    ContextDestroyed();
    EXPECT_FALSE(Media()->HasPendingActivity());
    Activate(/*release=*/true);
    test::RunPendingTasks();
    EXPECT_TRUE(Media()->paused());
    EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  }
  // Verify GCing the discarded resolver while its realm is still alive does not
  // trigger the detach DCHECK in ScriptPromiseResolverBase::Dispose().
  ASSERT_FALSE(
      Media()->GetDocument().GetExecutionContext()->IsContextDestroyed());
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
}

TEST_P(HTMLMediaElementPrerenderTest,
       UnsupportedSourceChecksPolicyAtRestrictedActivation) {
  VerifyUnsupportedSourceAtActivation(/*release=*/false, "NotAllowedError");
}

TEST_P(HTMLMediaElementPrerenderTest,
       UnsupportedSourceRejectsAtReleasedActivation) {
  VerifyUnsupportedSourceAtActivation(/*release=*/true, "NotSupportedError");
}

TEST_P(HTMLMediaElementPrerenderTest,
       AutoplayVisibilityPauseDoesNotCancelDeferredPlay) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }
  ScriptState::Scope scope(GetScriptState());
  PrepareMutedAttributeAutoplay(AutoplayPolicy::Type::kNoUserGestureRequired);
  Media()->setMuted(false);
  auto promise = PlayForBindings();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());

  UpdateAutoplayVisibility(false);
  test::RunPendingTasks();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());

  Activate(/*release=*/true);
  AllowPlaybackToComplete();
  EXPECT_FALSE(Media()->paused());
  EXPECT_EQ(v8::Promise::kFulfilled, promise.V8Promise()->State());
}

TEST_P(HTMLMediaElementTest,
       InitialAutoplayRestrictionDoesNotDeferOrdinaryHiddenPage) {
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDomWindow()->GetFrame());
  ScriptState::Scope scope(script_state);
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  OnFrameHidden();
  auto promise = Media()->playForBindings(script_state);
  promise.MarkAsSilent();
  ASSERT_EQ(v8::Promise::kRejected, promise.V8Promise()->State());

  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  OnFrameShown();
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  EXPECT_TRUE(Media()->paused());
  EXPECT_EQ(v8::Promise::kRejected, promise.V8Promise()->State());
}

TEST_P(HTMLMediaElementTest, ContentVisibilityMediaPlaybackDisabled) {
  ScopedContentVisibilityMediaPlaybackForTest scoped_feature(false);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  UpdateLifecyclePhases();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), SetVolumeMultiplier(_)).Times(0);
  Media()->GetDocument().body()->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: hidden"));
  UpdateLifecyclePhases();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  auto* listener = MakeGarbageCollected<EventCountingListener>();
  Media()->addEventListener(event_type_names::kVolumechange, listener);
  Media()->setVolume(0.5);
  test::RunPendingTasks();
  EXPECT_EQ(1, listener->count());
}

TEST_P(HTMLMediaElementTest,
       MutedWithoutPausingWhileSkippedByContentVisibility) {
  ScopedContentVisibilityMediaPlaybackForTest scoped_feature(true);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  UpdateLifecyclePhases();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), SetVolumeMultiplier(0));
  EXPECT_CALL(*MockMediaPlayer(), Pause(_)).Times(0);
  Media()->GetDocument().body()->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: hidden"));
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->muted());
  EXPECT_FALSE(Media()->paused());

  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), SetVolumeMultiplier(1));
  Media()->GetDocument().body()->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: visible"));
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->muted());
}

TEST_P(HTMLMediaElementTest, MutedWhenSelfSkippedByContentVisibility) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  ScopedContentVisibilityMediaPlaybackForTest scoped_feature(true);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  UpdateLifecyclePhases();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), SetVolumeMultiplier(0));
  Media()->setAttribute(html_names::kStyleAttr,
                        AtomicString("content-visibility: hidden"));
  UpdateLifecyclePhases();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
}

TEST_P(HTMLMediaElementTest, DefersEventsWhileSkippedByContentVisibility) {
  ScopedContentVisibilityMediaPlaybackForTest scoped_feature(true);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  UpdateLifecyclePhases();

  Media()->GetDocument().body()->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: hidden"));
  UpdateLifecyclePhases();
  test::RunPendingTasks();

  auto* listener = MakeGarbageCollected<EventCountingListener>();
  Media()->addEventListener(event_type_names::kVolumechange, listener);
  Media()->setVolume(0.5);
  Media()->setVolume(0.75);
  test::RunPendingTasks();
  EXPECT_EQ(listener->count(), 0);

  Media()->GetDocument().body()->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: visible"));
  UpdateLifecyclePhases();
  test::RunPendingTasks();
  EXPECT_EQ(listener->count(), 2);
}

TEST_P(HTMLMediaElementTest, PictureInPictureStaysAudibleWhenSkipped) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  ScopedContentVisibilityMediaPlaybackForTest scoped_feature(true);
  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  WaitForPlayer();
  UpdateLifecyclePhases();
  video->GetDocument().body()->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: hidden"));
  UpdateLifecyclePhases();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), SetVolumeMultiplier(1));
  video->SetPersistentState(true);
  EXPECT_FALSE(video->paused());

  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), SetVolumeMultiplier(0));
  video->SetPersistentState(false);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
}

TEST_P(HTMLMediaElementTest, VideoFrameAvailability) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  Media()->SetSrc(AtomicString("http://example.com/foo.mp4"));
  test::RunPendingTasks();

  auto* video = To<HTMLVideoElement>(Media());
  auto* player = static_cast<MockWebMediaPlayer*>(video->GetWebMediaPlayer());

  // Initially, video frame should be available.
  EXPECT_CALL(*player, HasAvailableVideoFrame()).WillRepeatedly(Return(true));
  EXPECT_CALL(*player, HasReadableVideoFrame()).WillRepeatedly(Return(true));
  video->UpdateVideoFrameAvailabilityForTest();
  media_player_observer().WaitForVideoFrameAvailability();
  EXPECT_TRUE(
      media_player_observer().received_video_frame_availability().value());

  // If encrypted, video frame should not be available.
  media_player_observer().ClearVideoFrameAvailability();
  video->SetIsEncryptedForTesting(true);
  video->UpdateVideoFrameAvailabilityForTest();
  media_player_observer().WaitForVideoFrameAvailability();
  EXPECT_FALSE(
      media_player_observer().received_video_frame_availability().value());

  // If not encrypted, video frame should be available again.
  media_player_observer().ClearVideoFrameAvailability();
  video->SetIsEncryptedForTesting(false);
  video->UpdateVideoFrameAvailabilityForTest();
  media_player_observer().WaitForVideoFrameAvailability();
  EXPECT_TRUE(
      media_player_observer().received_video_frame_availability().value());

  // If no readable frame, video frame should not be available.
  media_player_observer().ClearVideoFrameAvailability();
  EXPECT_CALL(*player, HasReadableVideoFrame()).WillRepeatedly(Return(false));
  video->UpdateVideoFrameAvailabilityForTest();
  media_player_observer().WaitForVideoFrameAvailability();
  EXPECT_FALSE(
      media_player_observer().received_video_frame_availability().value());
}

TEST_P(HTMLMediaElementTest, HardwareSecureVideo) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  WaitForPlayer();

  auto* video = To<HTMLVideoElement>(Media());
  auto* player = static_cast<MockWebMediaPlayer*>(video->GetWebMediaPlayer());
  EXPECT_CALL(*player, HasVideo()).WillRepeatedly(Return(true));

  // Software-secure (L3) encrypted playback should not report hardware-secure
  // video.
  NotifyMediaMetadataChanged(/*has_audio=*/true, /*has_video=*/true,
                             media::AudioCodec::kAAC, media::VideoCodec::kH264,
                             media::MediaContentType::kPersistent,
                             /*is_encrypted_media=*/true);
  media::CdmConfig sw_cdm_config;
  sw_cdm_config.use_hw_secure_codecs = false;
  NotifyCdmAttached(sw_cdm_config);
  test::RunPendingTasks();
  EXPECT_FALSE(
      media_player_observer().received_has_hardware_secure_video().has_value());

  // Attaching a hardware-secure (L1) CDM on encrypted video should notify true.
  media::CdmConfig hw_cdm_config;
  hw_cdm_config.use_hw_secure_codecs = true;
  NotifyCdmAttached(hw_cdm_config);
  media_player_observer().WaitForHasHardwareSecureVideo();
  EXPECT_TRUE(
      media_player_observer().received_has_hardware_secure_video().value());

  // Switching to unencrypted metadata clears the hardware-secure video state.
  media_player_observer().ClearHasHardwareSecureVideo();
  NotifyMediaMetadataChanged(/*has_audio=*/true, /*has_video=*/true,
                             media::AudioCodec::kAAC, media::VideoCodec::kH264,
                             media::MediaContentType::kPersistent,
                             /*is_encrypted_media=*/false);
  media_player_observer().WaitForHasHardwareSecureVideo();
  EXPECT_FALSE(
      media_player_observer().received_has_hardware_secure_video().value());

  // Switching back to encrypted metadata re-enables the hardware-secure state.
  media_player_observer().ClearHasHardwareSecureVideo();
  NotifyMediaMetadataChanged(/*has_audio=*/true, /*has_video=*/true,
                             media::AudioCodec::kAAC, media::VideoCodec::kH264,
                             media::MediaContentType::kPersistent,
                             /*is_encrypted_media=*/true);
  media_player_observer().WaitForHasHardwareSecureVideo();
  EXPECT_TRUE(
      media_player_observer().received_has_hardware_secure_video().value());

  // Audio-only metadata (no video track) clears the hardware-secure state.
  media_player_observer().ClearHasHardwareSecureVideo();
  EXPECT_CALL(*player, HasVideo()).WillRepeatedly(Return(false));
  NotifyMediaMetadataChanged(
      /*has_audio=*/true, /*has_video=*/false, media::AudioCodec::kAAC,
      media::VideoCodec::kUnknown, media::MediaContentType::kPersistent,
      /*is_encrypted_media=*/true);
  media_player_observer().WaitForHasHardwareSecureVideo();
  EXPECT_FALSE(
      media_player_observer().received_has_hardware_secure_video().value());
}

TEST_P(HTMLMediaElementTest, effectiveMediaVolume) {
  struct TestData {
    double volume;
    bool muted;
    double effective_volume;
  } test_data[] = {
      {0.0, false, 0.0}, {0.5, false, 0.5}, {1.0, false, 1.0},
      {0.0, true, 0.0},  {0.5, true, 0.0},  {1.0, true, 0.0},
  };

  for (const auto& data : test_data) {
    Media()->setVolume(data.volume);
    Media()->setMuted(data.muted);
    EXPECT_EQ(data.effective_volume, Media()->EffectiveMediaVolume());
  }
}

TEST_P(HTMLMediaElementTest, preloadType) {
  AtomicString auto_string("auto");
  AtomicString none_string("none");
  AtomicString metadata_string("metadata");
  struct TestData {
    bool data_saver_enabled;
    bool is_cellular;
    TestURLScheme src_scheme;
    AtomicString preload_to_set;
    AtomicString preload_expected;
  } test_data[] = {
      // Tests for conditions in which preload type should be overridden to
      // none_string.
      {false, false, TestURLScheme::kHttp, auto_string, auto_string},
      {true, false, TestURLScheme::kHttps, auto_string, auto_string},
      {true, false, TestURLScheme::kFtp, metadata_string, metadata_string},
      {false, false, TestURLScheme::kHttps, auto_string, auto_string},
      {false, false, TestURLScheme::kFile, auto_string, auto_string},
      {false, false, TestURLScheme::kData, metadata_string, metadata_string},
      {false, false, TestURLScheme::kBlob, auto_string, auto_string},
      {false, false, TestURLScheme::kFile, none_string, none_string},
      // Tests for conditions in which preload type should be overridden to
      // metadata_string.
      {false, true, TestURLScheme::kHttp, auto_string, metadata_string},
      {false, true, TestURLScheme::kHttp, AtomicString("scheme"),
       metadata_string},
      {false, true, TestURLScheme::kHttp, none_string, none_string},
      // Tests that the preload is overridden to metadata_string.
      {false, false, TestURLScheme::kHttp, AtomicString("foo"),
       metadata_string},
  };

  int index = 0;
  for (const auto& data : test_data) {
    GetNetworkStateNotifier().SetSaveDataEnabledOverride(
        data.data_saver_enabled);
    if (data.is_cellular) {
      GetNetworkStateNotifier().SetNetworkConnectionInfoOverride(
          true, WebConnectionType::kWebConnectionTypeCellular3G,
          WebEffectiveConnectionType::kTypeUnknown, 1.0, 2.0);
    } else {
      GetNetworkStateNotifier().ClearOverride();
    }
    SetCurrentSrc(SrcSchemeToURL(data.src_scheme));
    Media()->setPreload(data.preload_to_set);

    EXPECT_EQ(data.preload_expected, Media()->preload())
        << "preload type differs at index" << index;
    ++index;
  }
}

TEST_P(HTMLMediaElementTest, CouldPlayIfEnoughDataRespondsToPlay) {
  EXPECT_FALSE(CouldPlayIfEnoughData());
  Media()->Play();
  EXPECT_TRUE(CouldPlayIfEnoughData());
}

TEST_P(HTMLMediaElementTest, CouldPlayIfEnoughDataRespondsToEnded) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->Play();

  test::RunPendingTasks();

  MockWebMediaPlayer* mock_wmpi =
      reinterpret_cast<MockWebMediaPlayer*>(Media()->GetWebMediaPlayer());
  ASSERT_NE(mock_wmpi, nullptr);
  EXPECT_CALL(*mock_wmpi, IsEnded()).WillRepeatedly(Return(false));
  EXPECT_TRUE(CouldPlayIfEnoughData());

  // Playback can only end once the ready state is above kHaveMetadata.
  SetReadyState(HTMLMediaElement::kHaveFutureData);
  EXPECT_FALSE(Media()->paused());
  EXPECT_FALSE(Media()->ended());
  EXPECT_TRUE(CouldPlayIfEnoughData());

  // Now advance current time to duration and verify ended state.
  testing::Mock::VerifyAndClearExpectations(mock_wmpi);
  EXPECT_CALL(*mock_wmpi, CurrentTime())
      .WillRepeatedly(Return(Media()->duration()));
  EXPECT_CALL(*mock_wmpi, IsEnded()).WillRepeatedly(Return(true));
  EXPECT_FALSE(CouldPlayIfEnoughData());
  EXPECT_TRUE(Media()->ended());
}

TEST_P(HTMLMediaElementTest, CouldPlayIfEnoughDataRespondsToError) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->Play();

  test::RunPendingTasks();

  MockWebMediaPlayer* mock_wmpi =
      reinterpret_cast<MockWebMediaPlayer*>(Media()->GetWebMediaPlayer());
  EXPECT_NE(mock_wmpi, nullptr);
  EXPECT_TRUE(CouldPlayIfEnoughData());

  SetReadyState(HTMLMediaElement::kHaveMetadata);
  EXPECT_FALSE(Media()->paused());
  EXPECT_FALSE(Media()->ended());
  EXPECT_TRUE(CouldPlayIfEnoughData());

  SetError(MakeGarbageCollected<MediaError>(MediaError::kMediaErrDecode, ""));
  EXPECT_FALSE(CouldPlayIfEnoughData());
}

TEST_P(HTMLMediaElementTest, SetLatencyHint) {
  const double kNan = std::numeric_limits<double>::quiet_NaN();

  // Initial value.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  EXPECT_CALL(*MockMediaPlayer(), SetLatencyHint(NanSensitiveDoubleEq(kNan)));

  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Valid value.
  EXPECT_CALL(*MockMediaPlayer(), SetLatencyHint(NanSensitiveDoubleEq(1.0)));
  Media()->setLatencyHint(1.0);

  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Invalid value.
  EXPECT_CALL(*MockMediaPlayer(), SetLatencyHint(NanSensitiveDoubleEq(kNan)));
  Media()->setLatencyHint(-1.0);
}

TEST_P(HTMLMediaElementTest, CouldPlayIfEnoughDataInfiniteStreamNeverEnds) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->Play();

  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(), Duration())
      .WillRepeatedly(Return(std::numeric_limits<double>::infinity()));
  EXPECT_CALL(*MockMediaPlayer(), CurrentTime())
      .WillRepeatedly(Return(std::numeric_limits<double>::infinity()));

  SetReadyState(HTMLMediaElement::kHaveMetadata);
  EXPECT_FALSE(Media()->paused());
  EXPECT_FALSE(Media()->ended());
  EXPECT_TRUE(CouldPlayIfEnoughData());
}

TEST_P(HTMLMediaElementTest, AutoplayInitiated_DocumentActivation_Low_Gesture) {
  // Setup is the following:
  // - Policy: DocumentUserActivation (aka. unified autoplay)
  // - MEI: low;
  // - Frame received user gesture.
  ScopedMediaEngagementBypassAutoplayPoliciesForTest scoped_feature(true);
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);

  Media()->Play();

  EXPECT_FALSE(WasAutoplayInitiated());
}

TEST_P(HTMLMediaElementTest,
       AutoplayInitiated_DocumentActivation_High_Gesture) {
  // Setup is the following:
  // - Policy: DocumentUserActivation (aka. unified autoplay)
  // - MEI: high;
  // - Frame received user gesture.
  ScopedMediaEngagementBypassAutoplayPoliciesForTest scoped_feature(true);
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  SimulateHighMediaEngagement();
  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);

  Media()->Play();

  EXPECT_FALSE(WasAutoplayInitiated());
}

TEST_P(HTMLMediaElementTest,
       AutoplayInitiated_DocumentActivation_High_NoGesture) {
  // Setup is the following:
  // - Policy: DocumentUserActivation (aka. unified autoplay)
  // - MEI: high;
  // - Frame did not receive user gesture.
  ScopedMediaEngagementBypassAutoplayPoliciesForTest scoped_feature(true);
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  SimulateHighMediaEngagement();

  Media()->Play();

  EXPECT_TRUE(WasAutoplayInitiated());
}

TEST_P(HTMLMediaElementTest,
       InitialAutoplayRestrictionChangesAffectExistingElement) {
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);

  EXPECT_EQ(DOMExceptionCode::kNotAllowedError, Media()->Play());

  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  EXPECT_EQ(std::nullopt, Media()->Play());

  Media()->pause();
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError, Media()->Play());
}

TEST_P(HTMLMediaElementTest,
       ActivatedPlaybackReleasesRestrictionAndGestureLock) {
  Document& document = Media()->GetDocument();
  document.GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kUserGestureRequired);
  HTMLMediaElement* media;
  if (GetParam() == MediaTestParam::kAudio) {
    media = MakeGarbageCollected<HTMLAudioElement>(document);
  } else {
    media = MakeGarbageCollected<HTMLVideoElement>(document);
  }
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError, media->Play());
  document.GetPage()->SetInitialAutoplayRestrictionForTesting(true);
  LocalFrame::NotifyUserActivation(
      document.GetFrame(), mojom::UserActivationNotificationType::kTest);

  EXPECT_EQ(std::nullopt, media->Play());
  EXPECT_FALSE(document.GetPage()->HasInitialAutoplayRestriction());
  media->pause();
  EXPECT_TRUE(LocalFrame::ConsumeTransientUserActivation(document.GetFrame()));
  ASSERT_FALSE(LocalFrame::HasTransientUserActivation(document.GetFrame()));
  EXPECT_EQ(std::nullopt, media->Play());
}

TEST_P(HTMLMediaElementTest,
       InitialAutoplayRestrictionReleaseIgnoresStaleSnapshot) {
  Document& document = Media()->GetDocument();
  const auto id = base::UnguessableToken::Create();
  document.GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  document.GetPage()->SetInitialAutoplayRestriction(id, true);
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError, Media()->Play());

  LocalFrame::NotifyUserActivation(
      document.GetFrame(), mojom::UserActivationNotificationType::kTest);
  ASSERT_FALSE(document.GetPage()->HasInitialAutoplayRestriction());
  ASSERT_TRUE(LocalFrame::ConsumeTransientUserActivation(document.GetFrame()));
  ASSERT_FALSE(LocalFrame::HasTransientUserActivation(document.GetFrame()));

  document.GetPage()->SetInitialAutoplayRestriction(id, true);
  EXPECT_FALSE(document.GetPage()->HasInitialAutoplayRestriction());
  EXPECT_EQ(std::nullopt, Media()->Play());
}

TEST_F(HTMLVideoElementAutoplayTest,
       InitialAutoplayRestrictionReleaseCancelsQueuedVisibilityPause) {
  PrepareMutedAttributeAutoplay(AutoplayPolicy::Type::kNoUserGestureRequired);
  UpdateAutoplayVisibility(true);
  ASSERT_FALSE(Media()->paused());

  QueueInvisibleAutoplayIntersection();
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  test::RunPendingTasks();
  EXPECT_FALSE(HasAutoplayIntersectionObserver());
  EXPECT_FALSE(Media()->paused());
}

TEST_F(HTMLVideoElementAutoplayTest,
       InitialAutoplayRestrictionReleaseStopsVisibilityObservation) {
  PrepareMutedAttributeAutoplay(AutoplayPolicy::Type::kNoUserGestureRequired);
  UpdateAutoplayVisibility(true);
  ASSERT_FALSE(Media()->paused());

  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  QueueInvisibleAutoplayIntersection();
  test::RunPendingTasks();
  EXPECT_FALSE(HasAutoplayIntersectionObserver());
  EXPECT_FALSE(Media()->paused());
}

TEST_F(HTMLVideoElementAutoplayTest,
       InitialAutoplayRestrictionReleaseAllowsHiddenMutedAttributeAutoplay) {
  PrepareMutedAttributeAutoplay(AutoplayPolicy::Type::kNoUserGestureRequired);
  QueueInvisibleAutoplayIntersection();
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  test::RunPendingTasks();
  EXPECT_FALSE(HasAutoplayIntersectionObserver());
  EXPECT_FALSE(Media()->paused());
}

TEST_F(HTMLVideoElementAutoplayTest,
       InitialAutoplayRestrictionReleasePreservesMutedVisibilityPolicy) {
  PrepareMutedAttributeAutoplay(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  UpdateAutoplayVisibility(true);
  ASSERT_FALSE(Media()->paused());

  QueueInvisibleAutoplayIntersection();
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  test::RunPendingTasks();
  EXPECT_TRUE(HasAutoplayIntersectionObserver());
  EXPECT_TRUE(Media()->paused());
  UpdateAutoplayVisibility(true);
  EXPECT_FALSE(Media()->paused());

  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kUserGestureRequired);
  QueueInvisibleAutoplayIntersection();
  test::RunPendingTasks();
  EXPECT_TRUE(HasAutoplayIntersectionObserver());
  EXPECT_TRUE(Media()->paused());
  UpdateAutoplayVisibility(true);
  EXPECT_FALSE(Media()->paused());
}

TEST_P(HTMLMediaElementTest,
       InitialAutoplayRestrictionReleaseDoesNotStartAttributeAutoplay) {
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->SetBooleanAttribute(html_names::kAutoplayAttr, true);
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  EXPECT_TRUE(Media()->paused());
  EXPECT_FALSE(WasAutoplayInitiated());

  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);
  EXPECT_FALSE(
      Media()->GetDocument().GetPage()->HasInitialAutoplayRestriction());
  EXPECT_TRUE(LocalFrame::ConsumeTransientUserActivation(
      Media()->GetDocument().GetFrame()));
  test::RunPendingTasks();
  EXPECT_TRUE(Media()->paused());
  EXPECT_EQ(std::nullopt, Media()->Play());
}

TEST_P(HTMLMediaElementTest,
       InitialAutoplayRestrictionReleasePreservesDocumentPolicy) {
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError, Media()->Play());

  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError, Media()->Play());

  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(std::nullopt, Media()->Play());
}

TEST_F(HTMLVideoElementAutoplayTest,
       InitialAutoplayRestrictionAllowsMutedVideoButNotUnmuting) {
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError, Media()->Play());
  Media()->setMuted(true);
  EXPECT_EQ(std::nullopt, Media()->Play());
  ASSERT_FALSE(Media()->paused());
  Media()->setMuted(false);
  EXPECT_TRUE(Media()->paused());
}

TEST_F(HTMLVideoElementAutoplayTest,
       InitialAutoplayRestrictionReleaseAllowsUnmuting) {
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);
  Media()->setMuted(true);
  EXPECT_EQ(std::nullopt, Media()->Play());
  ASSERT_FALSE(Media()->paused());

  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  test::RunPendingTasks();
  ASSERT_FALSE(Media()->paused());
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(
      Media()->GetDocument().GetFrame()));
  Media()->setMuted(false);
  EXPECT_FALSE(Media()->paused());
}

TEST_F(HTMLVideoElementAutoplayTest,
       InitialAutoplayRestrictionReleasePreservesUnmutePolicy) {
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      true);
  Media()->setMuted(true);
  EXPECT_EQ(std::nullopt, Media()->Play());
  ASSERT_FALSE(Media()->paused());

  Media()->GetDocument().GetPage()->SetInitialAutoplayRestrictionForTesting(
      false);
  test::RunPendingTasks();
  ASSERT_FALSE(Media()->paused());
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(
      Media()->GetDocument().GetFrame()));
  Media()->setMuted(false);
  EXPECT_TRUE(Media()->paused());
}

TEST_F(HTMLVideoElementAutoplayTest,
       EffectivePreloadTypeAutoplayMutedFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine("", "DeferPreloadForAutoplayMutedVideos");

  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  Media()->setMuted(true);
  Media()->SetBooleanAttribute(html_names::kPlaysinlineAttr, true);
  Media()->SetBooleanAttribute(html_names::kAutoplayAttr, true);

  ASSERT_TRUE(Media()->paused());
  EXPECT_EQ(WebMediaPlayer::kPreloadAuto, Media()->EffectivePreloadType());
}

TEST_F(HTMLVideoElementAutoplayTest,
       EffectivePreloadTypeAutoplayMutedFlagEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine("DeferPreloadForAutoplayMutedVideos", "");

  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  Media()->setMuted(true);
  Media()->SetBooleanAttribute(html_names::kPlaysinlineAttr, true);
  Media()->SetBooleanAttribute(html_names::kAutoplayAttr, true);

  // Unset preload keeps metadata without recording preload UseCounters and
  // leaves the preload IDL getter unchanged.
  EXPECT_EQ(WebMediaPlayer::kPreloadMetaData, Media()->EffectivePreloadType());
  EXPECT_FALSE(Media()->GetDocument().IsUseCounted(
      WebFeature::kHTMLMediaElementPreloadDefault));
  EXPECT_EQ(AtomicString("metadata"), Media()->preload());

  // preload="none" stays promoted to metadata so metadata loads and the
  // visibility observer can still be registered.
  Media()->setPreload(AtomicString("none"));
  EXPECT_EQ(WebMediaPlayer::kPreloadMetaData, Media()->EffectivePreloadType());

  Media()->setPreload(AtomicString("metadata"));
  EXPECT_EQ(WebMediaPlayer::kPreloadMetaData, Media()->EffectivePreloadType());

  // Explicit preload="auto" and preload="" are preserved off cellular and
  // forced to metadata on cellular.
  GetNetworkStateNotifier().ClearOverride();
  Media()->setPreload(AtomicString("auto"));
  EXPECT_EQ(WebMediaPlayer::kPreloadAuto, Media()->EffectivePreloadType());

  Media()->setPreload(AtomicString(""));
  EXPECT_EQ(WebMediaPlayer::kPreloadAuto, Media()->EffectivePreloadType());

  GetNetworkStateNotifier().SetNetworkConnectionInfoOverride(
      true, WebConnectionType::kWebConnectionTypeCellular3G,
      WebEffectiveConnectionType::kTypeUnknown, 1.0, 2.0);
  EXPECT_EQ(WebMediaPlayer::kPreloadMetaData, Media()->EffectivePreloadType());
  Media()->setPreload(AtomicString("auto"));
  EXPECT_EQ(WebMediaPlayer::kPreloadMetaData, Media()->EffectivePreloadType());
  GetNetworkStateNotifier().ClearOverride();

  // kUserGestureRequired still defers paused muted video autoplay.
  Media()->removeAttribute(html_names::kPreloadAttr);
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kUserGestureRequired);
  EXPECT_EQ(WebMediaPlayer::kPreloadMetaData, Media()->EffectivePreloadType());

  // Playing elements switch back to auto preload.
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  EXPECT_EQ(std::nullopt, Media()->Play());
  ASSERT_FALSE(Media()->paused());
  EXPECT_EQ(WebMediaPlayer::kPreloadAuto, Media()->EffectivePreloadType());

  // kNoUserGestureRequired, audio elements, and unmuted autoplay are
  // unaffected; unlocked documents with muted video stay deferred because
  // visibility still gates attribute autoplay.
  Media()->pause();
  ASSERT_TRUE(Media()->paused());
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  EXPECT_EQ(WebMediaPlayer::kPreloadAuto, Media()->EffectivePreloadType());

  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(WebMediaPlayer::kPreloadMetaData, Media()->EffectivePreloadType());
  auto* audio = MakeGarbageCollected<HTMLAudioElement>(Media()->GetDocument());
  audio->setMuted(true);
  audio->SetBooleanAttribute(html_names::kAutoplayAttr, true);
  EXPECT_EQ(WebMediaPlayer::kPreloadAuto, audio->EffectivePreloadType());
  Media()->setMuted(false);
  EXPECT_EQ(WebMediaPlayer::kPreloadAuto, Media()->EffectivePreloadType());
}

TEST_F(HTMLVideoElementAutoplayTest,
       UpdateAutoplayVisibilityRestoresPreloadAfterPausedSetPreload) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine("DeferPreloadForAutoplayMutedVideos", "");

  PrepareMutedAttributeAutoplay(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  UpdateAutoplayVisibility(true);
  ASSERT_FALSE(Media()->paused());

  UpdateAutoplayVisibility(false);
  ASSERT_TRUE(Media()->paused());
  Media()->setPreload(AtomicString("metadata"));

  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), SetPreload(WebMediaPlayer::kPreloadAuto));
  UpdateAutoplayVisibility(true);
  ASSERT_FALSE(Media()->paused());
}

TEST_P(HTMLMediaElementTest, AutoplayInitiated_GestureRequired_Gesture) {
  // Setup is the following:
  // - Policy: user gesture is required.
  // - Frame received a user gesture.
  // - MEI doesn't matter as it's not used by the policy.
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kUserGestureRequired);
  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);

  Media()->Play();

  EXPECT_FALSE(WasAutoplayInitiated());
}

TEST_P(HTMLMediaElementTest, AutoplayInitiated_NoGestureRequired_Gesture) {
  // Setup is the following:
  // - Policy: no user gesture is required.
  // - Frame received a user gesture.
  // - MEI doesn't matter as it's not used by the policy.
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);

  Media()->Play();

  EXPECT_FALSE(WasAutoplayInitiated());
}

TEST_P(HTMLMediaElementTest, AutoplayInitiated_NoGestureRequired_NoGesture) {
  // Setup is the following:
  // - Policy: no user gesture is required.
  // - Frame did not receive a user gesture.
  // - MEI doesn't matter as it's not used by the policy.
  Media()->GetDocument().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);

  Media()->Play();

  EXPECT_TRUE(WasAutoplayInitiated());
}

TEST_P(HTMLMediaElementTest,
       DeferredMediaPlayerLoadDoesNotDelayWindowLoadEvent) {
  // Source isn't really important, we just need something to let load algorithm
  // run up to the point of calling WebMediaPlayer::Load().
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));

  // WebMediaPlayer will signal that it will defer loading to some later time.
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), Load(_, _, _, _))
      .WillOnce(Return(WebMediaPlayer::LoadTiming::kDeferred));

  // Window's 'load' event starts out "delayed".
  EXPECT_TRUE(ShouldDelayLoadEvent());
  Media()->load();
  test::RunPendingTasks();

  // No longer delayed because WMP loading is deferred.
  EXPECT_FALSE(ShouldDelayLoadEvent());
}

TEST_P(HTMLMediaElementTest, ImmediateMediaPlayerLoadDoesDelayWindowLoadEvent) {
  // Source isn't really important, we just need something to let load algorithm
  // run up to the point of calling WebMediaPlayer::Load().
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));

  // WebMediaPlayer will signal that it will do the load immediately.
  EXPECT_CALL(*MockMediaPlayer(), Load(_, _, _, _))
      .WillOnce(Return(WebMediaPlayer::LoadTiming::kImmediate));

  // Window's 'load' event starts out "delayed".
  EXPECT_TRUE(ShouldDelayLoadEvent());
  Media()->load();
  test::RunPendingTasks();

  // Still delayed because WMP loading is not deferred.
  EXPECT_TRUE(ShouldDelayLoadEvent());
}

TEST_P(HTMLMediaElementTest, DefaultTracksAreEnabled) {
  // Default tracks should start enabled, not be created then enabled.
  EXPECT_CALL(*MockMediaPlayer(), EnabledAudioTracksChanged(_)).Times(0);
  EXPECT_CALL(*MockMediaPlayer(), SelectedVideoTrackChanged(_)).Times(0);

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveFutureData);

  ASSERT_EQ(1u, Media()->audioTracks().length());
  ASSERT_EQ(1u, Media()->videoTracks().length());
  EXPECT_TRUE(Media()->audioTracks().AnonymousIndexedGetter(0)->enabled());
  EXPECT_TRUE(Media()->videoTracks().AnonymousIndexedGetter(0)->selected());
}

TEST_P(HTMLMediaElementTest, TrackChangeSourceDemuxerIsIgnored) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveFutureData);

  ASSERT_EQ(1u, Media()->audioTracks().length());
  ASSERT_EQ(1u, Media()->videoTracks().length());
  AudioTrack* audio_track = Media()->audioTracks().AnonymousIndexedGetter(0);
  VideoTrack* video_track = Media()->videoTracks().AnonymousIndexedGetter(0);

  // Tracks are enabled by default. Let's disable them to test enabling.
  // Use kScript source to ensure the player is notified.
  EXPECT_CALL(*MockMediaPlayer(),
              EnabledAudioTracksChanged(testing::Eq(std::nullopt)));
  audio_track->setEnabled(false);
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(),
              SelectedVideoTrackChanged(testing::Eq(std::nullopt)));
  video_track->setSelected(false);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Test AudioTrackChanged with kDemuxer.
  // We expect that EnabledAudioTracksChanged is NOT called for demuxer.
  EXPECT_CALL(*MockMediaPlayer(), EnabledAudioTracksChanged(_)).Times(0);
  audio_track->setEnabled(true, TrackBase::ChangeSource::kDemuxer);
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Test SelectedVideoTrackChanged with kDemuxer.
  // We expect that SelectedVideoTrackChanged is NOT called for demuxer.
  EXPECT_CALL(*MockMediaPlayer(), SelectedVideoTrackChanged(_)).Times(0);
  video_track->setSelected(true, TrackBase::ChangeSource::kDemuxer);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Disable the tracks again using a non-notifying source before testing the
  // script source.
  audio_track->setEnabled(false, TrackBase::ChangeSource::kDemuxer);
  video_track->setSelected(false, TrackBase::ChangeSource::kDemuxer);
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Test AudioTrackChanged with kScript.
  // We expect that EnabledAudioTracksChanged IS called for script.
  EXPECT_CALL(*MockMediaPlayer(),
              EnabledAudioTracksChanged(testing::Optional(audio_track->id())));
  audio_track->setEnabled(true, TrackBase::ChangeSource::kScript);
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Test SelectedVideoTrackChanged with kScript.
  // We expect that SelectedVideoTrackChanged IS called for script.
  EXPECT_CALL(*MockMediaPlayer(),
              SelectedVideoTrackChanged(testing::Optional(video_track->id())));
  video_track->setSelected(true, TrackBase::ChangeSource::kScript);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
}

TEST_P(HTMLMediaElementTest, SetTrackStateFromDemuxer) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveFutureData);

  ASSERT_EQ(1u, Media()->audioTracks().length());
  ASSERT_EQ(1u, Media()->videoTracks().length());
  AudioTrack* audio_track = Media()->audioTracks().AnonymousIndexedGetter(0);
  VideoTrack* video_track = Media()->videoTracks().AnonymousIndexedGetter(0);

  // Tracks are enabled by default. Let's disable them to test enabling.
  // Use kScript source to ensure the player is notified and we start from a
  // known state.
  EXPECT_CALL(*MockMediaPlayer(),
              EnabledAudioTracksChanged(testing::Eq(std::nullopt)));
  audio_track->setEnabled(false);
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(),
              SelectedVideoTrackChanged(testing::Eq(std::nullopt)));
  video_track->setSelected(false);
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  ASSERT_FALSE(audio_track->enabled());
  ASSERT_FALSE(video_track->selected());

  media::MediaTrack audio_media_track = media::MediaTrack::CreateAudioTrack(
      audio_track->id().Utf8(), media::MediaTrack::AudioKind::kMain, "", "",
      false, 0);
  media::MediaTrack video_media_track = media::MediaTrack::CreateVideoTrack(
      video_track->id().Utf8(), media::MediaTrack::VideoKind::kMain, "", "",
      false, 0);

  // We expect that EnabledAudioTracksChanged is NOT called for demuxer.
  EXPECT_CALL(*MockMediaPlayer(), EnabledAudioTracksChanged(_)).Times(0);
  Media()->SetTrackStateForTesting(audio_media_track,
                                   media::MediaTrack::State::kActive);
  test::RunPendingTasks();
  EXPECT_TRUE(audio_track->enabled());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // We expect that SelectedVideoTrackChanged is NOT called for demuxer.
  EXPECT_CALL(*MockMediaPlayer(), SelectedVideoTrackChanged(_)).Times(0);
  Media()->SetTrackStateForTesting(video_media_track,
                                   media::MediaTrack::State::kActive);
  test::RunPendingTasks();
  EXPECT_TRUE(video_track->selected());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Now test deactivation.
  EXPECT_CALL(*MockMediaPlayer(), EnabledAudioTracksChanged(_)).Times(0);
  Media()->SetTrackStateForTesting(audio_media_track,
                                   media::MediaTrack::State::kInactive);
  test::RunPendingTasks();
  EXPECT_FALSE(audio_track->enabled());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), SelectedVideoTrackChanged(_)).Times(0);
  Media()->SetTrackStateForTesting(video_media_track,
                                   media::MediaTrack::State::kInactive);
  test::RunPendingTasks();
  EXPECT_FALSE(video_track->selected());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
}

// Builds a non-loadable text track in the given mode/readiness, appends it to
// the media element, and marks it configured so AutomaticTrackSelection
// leaves its mode alone.
namespace {
TextTrack* AppendConfiguredTextTrack(HTMLMediaElement* media,
                                     TextTrackMode mode,
                                     TextTrack::ReadinessState readiness) {
  auto* track = MakeGarbageCollected<TextTrack>(
      V8TextTrackKind(V8TextTrackKind::Enum::kCaptions), g_empty_atom,
      g_empty_atom, *media);
  track->SetReadinessState(readiness);
  media->textTracks()->Append(track);
  track->SetModeEnum(mode);
  track->SetHasBeenConfigured(true);
  return track;
}
}  // namespace

// LoadInternal populates the pending-text-track snapshot with non-disabled,
// still-loading tracks.
TEST_P(HTMLMediaElementTest, TextTrackSnapshotPopulatedByLoadInternal) {
  TextTrack* track = AppendConfiguredTextTrack(Media(), TextTrackMode::kHidden,
                                               TextTrack::kLoading);

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  EXPECT_TRUE(PendingTextTracksContains(track));
  EXPECT_FALSE(TextTracksAreReady());

  // The ready-state gate lifts once the track finishes loading.
  track->SetReadinessState(TextTrack::kLoaded);
  EXPECT_TRUE(TextTracksAreReady());
}

// Disabled tracks are skipped by the snapshot.
TEST_P(HTMLMediaElementTest, TextTrackSnapshotSkipsDisabledTracks) {
  TextTrack* track = AppendConfiguredTextTrack(
      Media(), TextTrackMode::kDisabled, TextTrack::kLoading);

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  EXPECT_FALSE(PendingTextTracksContains(track));
  EXPECT_TRUE(TextTracksAreReady());
}

// Tracks already loaded (or failed to load) are skipped by the snapshot.
TEST_P(HTMLMediaElementTest, TextTrackSnapshotSkipsAlreadyLoadedTracks) {
  TextTrack* track = AppendConfiguredTextTrack(Media(), TextTrackMode::kHidden,
                                               TextTrack::kLoaded);

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  EXPECT_FALSE(PendingTextTracksContains(track));
  EXPECT_TRUE(TextTracksAreReady());
}

// While the blocked-on-parser flag is set, TextTracksAreReady() must return
// false even when the pending list is empty.
TEST_P(HTMLMediaElementTest, TextTracksAreReadyFalseWhileBlockedOnParser) {
  ASSERT_TRUE(TextTracksAreReady());

  Media()->BeginParsingChildren();
  EXPECT_FALSE(TextTracksAreReady());

  FinishParsingChildren();
  EXPECT_TRUE(TextTracksAreReady());
}

// On parser pop, FinishParsingChildren must populate the pending text tracks
// list, so a default <track> that was just promoted gates ReadyState until it
// finishes loading.
TEST_P(HTMLMediaElementTest, FinishParsingChildrenPopulatesPendingTracks) {
  Media()->BeginParsingChildren();
  TextTrack* track = AppendConfiguredTextTrack(Media(), TextTrackMode::kHidden,
                                               TextTrack::kLoading);
  ASSERT_FALSE(PendingTextTracksContains(track));
  ASSERT_FALSE(TextTracksAreReady());

  FinishParsingChildren();

  EXPECT_TRUE(PendingTextTracksContains(track));
  EXPECT_FALSE(TextTracksAreReady());
}

// Repeated AddPendingTextTracksFromCurrentList calls do not duplicate entries.
TEST_P(HTMLMediaElementTest, AddPendingTextTracksFromCurrentListIsIdempotent) {
  TextTrack* track = AppendConfiguredTextTrack(Media(), TextTrackMode::kHidden,
                                               TextTrack::kLoading);

  AddPendingTextTracksFromCurrentList();
  AddPendingTextTracksFromCurrentList();
  AddPendingTextTracksFromCurrentList();

  EXPECT_EQ(1u, PendingTextTracksCount(track));
  EXPECT_FALSE(TextTracksAreReady());
}

// Each resource selection cycle clears the snapshot, so a previously-captured
// track that is no longer eligible (e.g. now disabled) is not retained.
TEST_P(HTMLMediaElementTest,
       ResourceSelectionAlgorithmClearsTextTrackSnapshot) {
  TextTrack* track = AppendConfiguredTextTrack(Media(), TextTrackMode::kHidden,
                                               TextTrack::kLoading);

  // First load cycle captures the track.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_TRUE(PendingTextTracksContains(track));
  EXPECT_FALSE(TextTracksAreReady());

  // Disable the track and start a new load cycle. The clear runs synchronously
  // from load(); avoid pumping tasks so we don't create a second player.
  track->SetModeEnum(TextTrackMode::kDisabled);
  Media()->load();
  EXPECT_FALSE(PendingTextTracksContains(track));
  EXPECT_TRUE(TextTracksAreReady());

  // The later populate step must also skip the now-disabled track.
  AddPendingTextTracksFromCurrentList();
  EXPECT_FALSE(PendingTextTracksContains(track));
  EXPECT_TRUE(TextTracksAreReady());
}

// Ensure a visibility observer is created for lazy loading.
TEST_P(HTMLMediaElementTest, VisibilityObserverCreatedForLazyLoad) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(), DidLazyLoad()).WillRepeatedly(Return(true));

  SetReadyState(HTMLMediaElement::kHaveFutureData);
  EXPECT_EQ(HasLazyLoadObserver(), GetParam() == MediaTestParam::kVideo);
}

TEST_P(HTMLMediaElementTest, LoadAlgorithmResetsLazyMediaLoadState) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);

  SetLazyMediaLoadStateToFullMediaForTesting();
  Media()->load();

  EXPECT_TRUE(IsLazyMediaLoadStateNoneForTesting());
}

TEST_P(HTMLMediaElementTest, ClearMediaPlayerResetsLazyMediaLoadState) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);

  SetLazyMediaLoadStateToDeferredForTesting();
  ClearMediaPlayer();

  EXPECT_TRUE(IsLazyMediaLoadStateNoneForTesting());
}

// The loading attribute's missing value default is the Eager state, so
// removing it from a deferred element must resume loading.
// https://html.spec.whatwg.org/#attr-media-loading
TEST_P(HTMLMediaElementTest, RemovingLoadingAttributeResumesDeferredMedia) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("lazy"));
  SetLazyMediaLoadStateToDeferredForTesting();

  Media()->removeAttribute(html_names::kLoadingAttr);

  EXPECT_TRUE(Media()->IsLazyLoadResumed());
}

// The loading attribute's invalid value default is also the Eager state.
TEST_P(HTMLMediaElementTest, InvalidLoadingAttributeResumesDeferredMedia) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("lazy"));
  SetLazyMediaLoadStateToDeferredForTesting();

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("foo"));

  EXPECT_TRUE(Media()->IsLazyLoadResumed());
}

TEST_P(HTMLMediaElementTest, EagerLoadingAttributeResumesDeferredMedia) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("lazy"));
  SetLazyMediaLoadStateToDeferredForTesting();

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("eager"));

  EXPECT_TRUE(Media()->IsLazyLoadResumed());
}

TEST_P(HTMLMediaElementTest, LazyLoadingAttributeKeepsMediaDeferred) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("lazy"));
  SetLazyMediaLoadStateToDeferredForTesting();

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("LAZY"));

  EXPECT_TRUE(Media()->IsLazyLoadDeferred());
}

TEST_P(HTMLMediaElementTest, DomInteractive) {
  EXPECT_FALSE(Media()->GetDocument().GetTiming().DomInteractive().is_null());
}

TEST_P(HTMLMediaElementTest, ContextFrozen) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->Play();

  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveFutureData);

  // Set to frozen.
  EXPECT_CALL((*MockMediaPlayer()), OnFrozen());
  GetExecutionContext()->SetLifecycleState(
      mojom::blink::FrameLifecycleState::kFrozen);
  EXPECT_TRUE(Media()->paused());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Now, the media should stay paused.
  GetExecutionContext()->SetLifecycleState(
      mojom::blink::FrameLifecycleState::kRunning);
  EXPECT_TRUE(Media()->paused());
}

TEST_P(HTMLMediaElementTest, GcMarkingNoAllocWebTimeRanges) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  auto* thread_state = ThreadState::Current();
  ThreadState::NoAllocationScope no_allocation_scope(thread_state);
  EXPECT_FALSE(thread_state->IsAllocationAllowed());
  // Use of TimeRanges is not allowed during GC marking (crbug.com/970150)
#if DCHECK_IS_ON()
  EXPECT_DEATH_IF_SUPPORTED(MakeGarbageCollected<TimeRanges>(0, 0), "");
#endif  // DCHECK_IS_ON()
  // Instead of using TimeRanges, WebTimeRanges can be used without GC
  Vector<WebTimeRanges> ranges = {WebTimeRanges(0, 0)};
}

// Reproduce crbug.com/970150
TEST_P(HTMLMediaElementTest, GcMarkingNoAllocHasActivity) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->Play();

  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveFutureData);
  SetError(MakeGarbageCollected<MediaError>(MediaError::kMediaErrDecode, ""));

  EXPECT_FALSE(Media()->paused());

  auto* thread_state = ThreadState::Current();
  ThreadState::NoAllocationScope no_allocation_scope(thread_state);
  EXPECT_FALSE(thread_state->IsAllocationAllowed());
  Media()->HasPendingActivity();
}

TEST_P(HTMLMediaElementTest, CapturesRedirectedSrc) {
  // Verify that the element captures the redirected URL.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->Play();
  test::RunPendingTasks();

  // Should start at the original.
  EXPECT_EQ(Media()->downloadURL(), Media()->currentSrc());

  KURL redirected_url("https://redirected.com");
  EXPECT_CALL(*MockMediaPlayer(), GetSrcAfterRedirects())
      .WillRepeatedly(Return(GURL(redirected_url)));
  SetReadyState(HTMLMediaElement::kHaveFutureData);

  EXPECT_EQ(Media()->downloadURL(), redirected_url);
}

TEST_P(HTMLMediaElementTest, EmptyRedirectedSrcUsesOriginal) {
  // If the player returns an empty URL for the redirected src, then the element
  // should continue using currentSrc().
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->Play();
  test::RunPendingTasks();
  EXPECT_EQ(Media()->downloadURL(), Media()->currentSrc());
  SetReadyState(HTMLMediaElement::kHaveFutureData);
  EXPECT_EQ(Media()->downloadURL(), Media()->currentSrc());
}

TEST_P(HTMLMediaElementTest, NoPendingActivityAfterCurrentData) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  MockWebMediaPlayer* mock_wmpi =
      reinterpret_cast<MockWebMediaPlayer*>(Media()->GetWebMediaPlayer());
  EXPECT_CALL(*mock_wmpi, WouldTaintOrigin()).WillRepeatedly(Return(true));
  EXPECT_NE(mock_wmpi, nullptr);

  EXPECT_TRUE(MediaShouldBeOpaque());
  EXPECT_TRUE(Media()->HasPendingActivity());
  EXPECT_CALL(*MockMediaPlayer(), GetSrcAfterRedirects)
      .WillRepeatedly(Return(GURL()));
  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  SetReadyState(HTMLMediaElement::kHaveCurrentData);
  test::RunPendingTasks();
  EXPECT_FALSE(Media()->HasPendingActivity());
}

TEST_P(HTMLMediaElementTest, OnTimeUpdate_DurationChange) {
  // Prepare the player.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  // Change from no duration to 1s will trigger OnTimeUpdate().
  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->DurationChanged(1, false);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Change from 1s to 2s will trigger OnTimeUpdate().
  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->DurationChanged(2, false);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // No duration change -> no OnTimeUpdate().
  Media()->DurationChanged(2, false);
}

TEST_P(HTMLMediaElementTest, OnTimeUpdate_PlayPauseSetRate) {
  // Prepare the player.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->Play();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->setPlaybackRate(0.5);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate()).Times(testing::AtLeast(1));
  Media()->pause();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->setPlaybackRate(1.5);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->Play();
}

// Test ensures that WebMediaPlayer is always told about pause events,
// even if already paused.
TEST_P(HTMLMediaElementTest, WebMediaPlayerIsPaused) {
  // Prepare the player.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  // Prior to HaveMetadata, Play/Pause won't be delivered to the player.
  EXPECT_CALL(*MockMediaPlayer(), Pause(_)).Times(0);
  Media()->Play();
  Media()->pause();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // After metadata pause should be delivered even if already paused.
  SetReadyState(HTMLMediaElement::kHaveMetadata);
  EXPECT_CALL(*MockMediaPlayer(),
              Pause(WebMediaPlayer::PauseReason::kPauseCalled))
      .Times(2);
  Media()->pause();
  Media()->pause();
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
}

TEST_P(HTMLMediaElementTest, OnTimeUpdate_ReadyState) {
  // Prepare the player.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  // The ready state affects the progress of media time, so the player should
  // be kept informed.
  EXPECT_CALL(*MockMediaPlayer(), GetSrcAfterRedirects)
      .WillRepeatedly(Return(GURL()));
  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  SetReadyState(HTMLMediaElement::kHaveCurrentData);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  SetReadyState(HTMLMediaElement::kHaveFutureData);
}

TEST_P(HTMLMediaElementTest, OnTimeUpdate_Seeking) {
  // Prepare the player and seekable ranges -- setCurrentTime()'s prerequisites.
  WebTimeRanges seekable;
  seekable.Add(0, 3);
  EXPECT_CALL(*MockMediaPlayer(), Seekable).WillRepeatedly(Return(seekable));
  EXPECT_CALL(*MockMediaPlayer(), GetSrcAfterRedirects)
      .WillRepeatedly(Return(GURL()));
  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveCurrentData);

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->setCurrentTime(1);
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  EXPECT_CALL(*MockMediaPlayer(), Seekable).WillRepeatedly(Return(seekable));
  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());
  Media()->setCurrentTime(2);
}

TEST_P(HTMLMediaElementTest, ShowPosterFlag_InitiallyTrue) {
  // ShowPosterFlag should be true upon initialization
  EXPECT_TRUE(Media()->IsShowPosterFlagSet());

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  EXPECT_TRUE(Media()->IsShowPosterFlagSet());

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // ShowPosterFlag should still be true once video is ready to play
  EXPECT_TRUE(Media()->IsShowPosterFlagSet());
}

TEST_P(HTMLMediaElementTest, ShowPosterFlag_FalseAfterPlay) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  Media()->Play();
  test::RunPendingTasks();

  // ShowPosterFlag should be false once video is playing
  ASSERT_FALSE(Media()->paused());
  EXPECT_FALSE(Media()->IsShowPosterFlagSet());
}

TEST_P(HTMLMediaElementTest, ShowPosterFlag_FalseAfterSeek) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  ASSERT_NE(Media()->duration(), 0.0);
  Media()->setCurrentTime(Media()->duration() / 2);
  test::RunPendingTasks();

  EXPECT_FALSE(Media()->IsShowPosterFlagSet());
}

TEST_P(HTMLMediaElementTest, ShowPosterFlag_FalseAfterAutoPlay) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  Media()->SetBooleanAttribute(html_names::kAutoplayAttr, true);
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  ASSERT_TRUE(WasAutoplayInitiated());
  ASSERT_FALSE(Media()->paused());
  EXPECT_FALSE(Media()->IsShowPosterFlagSet());
}

TEST_P(HTMLMediaElementTest, ShowPosterFlag_FalseAfterPlayBeforeReady) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));

  // Initially we have nothing, we're not playing, trying to play, and the 'show
  // poster' flag is set
  EXPECT_EQ(Media()->getReadyState(), HTMLMediaElement::kHaveNothing);
  EXPECT_TRUE(Media()->paused());
  EXPECT_FALSE(PotentiallyPlaying());
  EXPECT_TRUE(Media()->IsShowPosterFlagSet());

  // Attempt to begin playback
  Media()->Play();
  test::RunPendingTasks();

  // We still have no data, but we're not paused, and the 'show poster' flag is
  // not set
  EXPECT_EQ(Media()->getReadyState(), HTMLMediaElement::kHaveNothing);
  EXPECT_FALSE(Media()->paused());
  EXPECT_FALSE(PotentiallyPlaying());
  EXPECT_FALSE(Media()->IsShowPosterFlagSet());

  // Pretend we have data to begin playback
  SetReadyState(HTMLMediaElement::kHaveFutureData);

  // We should have data, be playing, and the show poster flag should be unset
  EXPECT_EQ(Media()->getReadyState(), HTMLMediaElement::kHaveFutureData);
  EXPECT_FALSE(Media()->paused());
  EXPECT_TRUE(PotentiallyPlaying());
  EXPECT_FALSE(Media()->IsShowPosterFlagSet());
}

TEST_P(HTMLMediaElementTest, SendMediaPlayingToObserver) {
  WaitForPlayer();

  NotifyMediaPlaying();
  EXPECT_TRUE(ReceivedMessageMediaPlaying());
}

TEST_P(HTMLMediaElementTest, SendMediaPausedToObserver) {
  WaitForPlayer();

  NotifyMediaPaused(true);
  EXPECT_TRUE(ReceivedMessageMediaPaused(true));

  NotifyMediaPaused(false);
  EXPECT_TRUE(ReceivedMessageMediaPaused(false));
}

TEST_P(HTMLMediaElementTest, SendMutedStatusChangeToObserver) {
  WaitForPlayer();

  NotifyMutedStatusChange(true);
  EXPECT_TRUE(ReceivedMessageMutedStatusChange(true));

  NotifyMutedStatusChange(false);
  EXPECT_TRUE(ReceivedMessageMutedStatusChange(false));
}

TEST_P(HTMLMediaElementTest, SendMediaMetadataChangedToObserver) {
  WaitForPlayer();

  bool has_audio = false;
  bool has_video = true;
  bool is_encrypted_media = false;
  media::AudioCodec audio_codec = media::AudioCodec::kUnknown;
  media::VideoCodec video_codec = media::VideoCodec::kUnknown;
  media::MediaContentType media_content_type =
      media::MediaContentType::kTransient;

  NotifyMediaMetadataChanged(has_audio, has_video, audio_codec, video_codec,
                             media_content_type, is_encrypted_media);
  EXPECT_TRUE(ReceivedMessageMediaMetadataChanged(has_audio, has_video,
                                                  media_content_type));
  // Change values and test again.
  has_audio = true;
  has_video = false;
  media_content_type = media::MediaContentType::kOneShot;
  NotifyMediaMetadataChanged(has_audio, has_video, audio_codec, video_codec,
                             media_content_type, is_encrypted_media);
  EXPECT_TRUE(ReceivedMessageMediaMetadataChanged(has_audio, has_video,
                                                  media_content_type));

  // Send codecs. Video Codec will be ignored since `has_video` is false.
  audio_codec = media::AudioCodec::kAAC;
  video_codec = media::VideoCodec::kH264;
  NotifyMediaMetadataChanged(has_audio, has_video, audio_codec, video_codec,
                             media_content_type, is_encrypted_media);
  EXPECT_TRUE(ReceivedRemotePlaybackMetadataChange(
      media_session::mojom::blink::RemotePlaybackMetadata::New(
          "unknown", String(media::GetCodecName(audio_codec)), false, false,
          String(), is_encrypted_media)));

  has_video = true;
  NotifyMediaMetadataChanged(has_audio, has_video, audio_codec, video_codec,
                             media_content_type, is_encrypted_media);
  EXPECT_TRUE(ReceivedRemotePlaybackMetadataChange(
      media_session::mojom::blink::RemotePlaybackMetadata::New(
          String(media::GetCodecName(video_codec)),
          String(media::GetCodecName(audio_codec)), false, false, String(),
          is_encrypted_media)));
}

TEST_P(HTMLMediaElementTest, SendMediaSizeChangeToObserver) {
  WaitForPlayer();

  const gfx::Size kTestMediaSizeChangedValue(16, 9);
  NotifyMediaSizeChange(kTestMediaSizeChangedValue);
  EXPECT_TRUE(ReceivedMessageMediaSizeChange(kTestMediaSizeChangedValue));
}

TEST_P(HTMLMediaElementTest, SendRemotePlaybackMetadataChangeToObserver) {
  WaitForPlayer();
  media::VideoCodec video_codec = media::VideoCodec::kH264;
  media::AudioCodec audio_codec = media::AudioCodec::kAAC;
  bool is_remote_playback_disabled = true;
  bool is_remote_playback_started = false;
  bool is_encrypted_media = false;
  NotifyMediaMetadataChanged(true, true, audio_codec, video_codec,
                             media::MediaContentType::kTransient,
                             is_encrypted_media);
  NotifyRemotePlaybackDisabled(is_remote_playback_disabled);
  EXPECT_TRUE(ReceivedRemotePlaybackMetadataChange(
      media_session::mojom::blink::RemotePlaybackMetadata::New(
          String(media::GetCodecName(video_codec)),
          String(media::GetCodecName(audio_codec)), is_remote_playback_disabled,
          is_remote_playback_started, String(), is_encrypted_media)));
}

TEST_P(HTMLMediaElementTest, SendUseAudioServiceChangedToObserver) {
  WaitForPlayer();

  NotifyUseAudioServiceChanged(false);
  EXPECT_TRUE(ReceivedMessageUseAudioServiceChanged(false));

  NotifyUseAudioServiceChanged(true);
  EXPECT_TRUE(ReceivedMessageUseAudioServiceChanged(true));
}

TEST_P(HTMLMediaElementTest,
       ControlsVisibilityUserChoiceOverridesControlsAttr) {
  // Enable scripts to prevent controls being shown due to no scripts.
  Media()->GetDocument().GetSettings()->SetScriptEnabled(true);

  // Setting the controls attribute to true should show the controls.
  Media()->SetBooleanAttribute(html_names::kControlsAttr, true);
  EXPECT_TRUE(ControlsVisible());

  // Setting it to false should hide them.
  Media()->SetBooleanAttribute(html_names::kControlsAttr, false);
  EXPECT_FALSE(ControlsVisible());

  // If the user explicitly shows them, that should override the controls
  // attribute.
  Media()->SetUserWantsControlsVisible(true);
  EXPECT_TRUE(ControlsVisible());

  // Setting the controls attribute to false again should do nothing.
  Media()->SetBooleanAttribute(html_names::kControlsAttr, false);
  EXPECT_TRUE(ControlsVisible());

  // If the user explicitly hides the controls, that should also override any
  // controls attribute setting.
  Media()->SetUserWantsControlsVisible(false);
  EXPECT_FALSE(ControlsVisible());

  // So setting the controls attribute to true should not show the controls.
  Media()->SetBooleanAttribute(html_names::kControlsAttr, true);
  EXPECT_FALSE(ControlsVisible());
}

TEST_P(HTMLMediaElementTest,
       MediaShouldShowAllControlsDependsOnControlslistAttr) {
  // Enable scripts to prevent controls being shown due to no scripts.
  Media()->GetDocument().GetSettings()->SetScriptEnabled(true);

  // Setting the controls attribute to true should show the controls.
  Media()->SetBooleanAttribute(html_names::kControlsAttr, true);
  EXPECT_TRUE(MediaShouldShowAllControls());

  // Setting the controlsList attribute to a valid value should not show the
  // controls.
  Media()->setAttribute(blink::html_names::kControlslistAttr,
                        AtomicString("nofullscreen"));
  EXPECT_FALSE(MediaShouldShowAllControls());

  // Removing the controlsList attribute should show the controls.
  Media()->removeAttribute(blink::html_names::kControlslistAttr);
  EXPECT_TRUE(MediaShouldShowAllControls());

  // Setting the controlsList attribute to an invalid value should still show
  // the controls.
  Media()->setAttribute(blink::html_names::kControlslistAttr,
                        AtomicString("foo"));
  EXPECT_TRUE(MediaShouldShowAllControls());

  // Setting the controlsList attribute to another valid value should not show
  // the controls.
  Media()->setAttribute(blink::html_names::kControlslistAttr,
                        AtomicString("noplaybackrate"));
  EXPECT_FALSE(MediaShouldShowAllControls());

  // If the user explicitly shows them, that should override the controlsList
  // attribute.
  Media()->SetUserWantsControlsVisible(true);
  EXPECT_TRUE(MediaShouldShowAllControls());
}

TEST_P(HTMLMediaElementTest,
       DestroyMediaPlayerWhenSwitchingSameOriginDocumentsIfReuseIsNotEnabled) {
  // Ensure that the WebMediaPlayer is destroyed when moving to a same-origin
  // document, if `kDocumentPictureInPictureAPI` is not enabled.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(false);
  MoveElementAndTestPlayerDestruction(
      "https://a.com", "https://a.com",
      /*should_destroy=*/true,
      /*is_new_document_picture_in_picture=*/false,
      /*is_old_document_picture_in_picture=*/false,
      /*is_new_document_opener=*/false,
      /*is_old_document_opener=*/false);
}

TEST_P(
    HTMLMediaElementTest,
    DestroyMediaPlayerWhenSwitchingDifferentOriginDocumentsIfReuseIsNotEnabled) {
  // Ensure that the WebMediaPlayer is destroyed when moving to a new origin
  // document, if `kDocumentPictureInPictureAPI` is not enabled.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(false);
  MoveElementAndTestPlayerDestruction(
      "https://a.com", "https://b.com",
      /*should_destroy=*/true,
      /*is_new_document_picture_in_picture=*/false,
      /*is_old_document_picture_in_picture=*/false,
      /*is_new_document_opener=*/false,
      /*is_old_document_opener=*/false);
}

TEST_P(
    HTMLMediaElementTest,
    DoNotDestroyMediaPlayerWhenSwitchingSameOriginDocumentsIfReuseIsEnabled) {
  // Ensure that the WebMediaPlayer is re-used when moving to a same-origin
  // document, if `kDocumentPictureInPictureAPI` is enabled.  Note that this
  // also tests moving from pip back to the opener, which should be retained.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  MoveElementAndTestPlayerDestruction(
      "https://a.com", "https://a.com",
      /*should_destroy=*/false,
      /*is_new_document_picture_in_picture=*/true,
      /*is_old_document_picture_in_picture=*/false,
      /*is_new_document_opener=*/false,
      /*is_old_document_opener=*/true);
}

TEST_P(
    HTMLMediaElementTest,
    DestroyMediaPlayerWhenSwitchingSameOriginDocumentsIfNewDocumentIsNotInPictureInPicture) {
  // Ensure that the WebMediaPlayer is destroyed when moving to a same-origin
  // document when the new frame is in picture in picture window, if
  // 'kDocumentPictureInPictureAPI' is enabled.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  MoveElementAndTestPlayerDestruction(
      "https//a.com", "https://a.com",
      /*should_destroy=*/true,
      /*is_new_document_picture_in_picture=*/false,
      /*is_old_document_picture_in_picture=*/false,
      /*is_new_document_opener=*/false,
      /*is_old_document_opener=*/false);
}

TEST_P(
    HTMLMediaElementTest,
    DestroyMediaPlayerWhenSwitchingSameOriginDocumentsIfFirstDocumentIsInPictureInPicture) {
  // Ensure that the WebMediaPlayer is destroyed when moving to a same-origin
  // document when the old document is in picture-in-picture window on the first
  // move, if `kDocumentPictureInPictureAPI` is enabled.  Note that, on
  // subsequent moves, we'd expect it to be retained.  For the special case
  // where the element is never added to the opener, it should be destroyed.
  // See `HTMLMediaElement::ShouldReusePlayer()` for more information.  Note
  // that the 'retained' case is tested elsewhere, since `MoveElement...` tests
  // moving to the new document and also back to the old one: see
  // `DoNotDestroyMediaPlayerWhenSwitchingSameOriginDocumentsIfReuseIsEnabled`.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  MoveElementAndTestPlayerDestruction(
      "https://a.com", "https://a.com",
      /*should_destroy=*/true,
      /*is_new_document_picture_in_picture=*/false,
      /*is_old_document_picture_in_picture=*/true,
      /*is_new_document_opener=*/true,
      /*is_old_document_opener=*/false);
}

TEST_P(
    HTMLMediaElementTest,
    DestroyMediaPlayerWhenSwitchingSameOriginDocumentsIfNotOpenerPipRelation) {
  // Ensure that the WebMediaPlayer is destroyed when moving to a
  // same-origin document when the new document is in picture-in-picture window
  // but not opened from old document.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  MoveElementAndTestPlayerDestruction(
      "https://a.com", "https://a.com",
      /*should_destroy=*/true,
      /*is_new_document_picture_in_picture=*/true,
      /*is_old_document_picture_in_picture=*/false,
      /*is_new_document_opener=*/false,
      /*is_old_document_opener=*/false);
}

TEST_P(
    HTMLMediaElementTest,
    DestroyMediaPlayerWhenSwitchingDifferentOriginDocumentsIfReuseIsEnabled) {
  // Ensure that the WebMediaPlayer is destroyed when moving to a new origin
  // document, if `kDocumentPictureInPictureAPI` is enabled. Re-use should only
  // occur if it's a same-origin document.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  MoveElementAndTestPlayerDestruction(
      "https://a.com", "https://b.com",
      /*should_destroy=*/true,
      /*is_new_document_picture_in_picture=*/true,
      /*is_old_document_picture_in_picture=*/false,
      /*is_new_document_opener=*/false,
      /*is_old_document_opener=*/true);
}

TEST_P(HTMLMediaElementTest,
       DestroyMediaPlayerWhenUnloadingOpenerIfReuseIsEnabled) {
  // Ensure that the WebMediaPlayer is re-used, that navigating the opener away
  // causes the player to be destroyed.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  const char* origin = "https://a.com";
  SetSecurityOrigin(origin);
  WaitForPlayer();
  auto new_dummy_page_holder =
      CreatePictureInPicturePage(origin, Media()->GetDocument().domWindow());
  new_dummy_page_holder->GetDocument().adoptNode(Media(), ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(WasPlayerDestroyed());
  GetDomWindow()->FrameDestroyed();
  EXPECT_TRUE(WasPlayerDestroyed());
}

TEST_P(HTMLMediaElementTest,
       CreateMediaPlayerAfterMovingElementUsesOpenerFrameIfReuseIsEnabled) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  // Move the element before creating the player.
  const char* origin = "https://a.com";
  SetSecurityOrigin(origin);
  auto new_dummy_page_holder =
      CreatePictureInPicturePage(origin, Media()->GetDocument().domWindow());
  Document& new_document = new_dummy_page_holder->GetDocument();
  LocalFrame* old_frame = Media()->GetDocument().GetFrame();
  EXPECT_EQ(old_frame, Media()->LocalFrameForPlayer());
  new_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  // The element should still use the original frame.
  EXPECT_EQ(old_frame, Media()->LocalFrameForPlayer());
}

TEST_P(HTMLMediaElementTest,
       CreateMediaPlayerAfterMovingElementUsesNewFrameIfReuseIsNotEnabled) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(false);
  // Move the element before creating the player.
  const char* origin = "https://a.com";
  SetSecurityOrigin(origin);
  auto new_dummy_page_holder =
      CreatePageWithSecurityOrigin(origin, /*is_picture_in_picture=*/false);
  Document& new_document = new_dummy_page_holder->GetDocument();
  LocalFrame* old_frame = Media()->GetDocument().GetFrame();
  EXPECT_EQ(old_frame, Media()->LocalFrameForPlayer());
  new_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  // The element should no longer use the original frame.
  EXPECT_NE(old_frame, Media()->LocalFrameForPlayer());
}

TEST_P(HTMLMediaElementTest,
       RetainsOpenerWindowAcrossDocumentReplacementAndDestroysOnOpenerUnload) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  Document* initial_opener_document = &Media()->GetDocument();
  LocalFrame* opener_frame = initial_opener_document->GetFrame();
  LocalDOMWindow* opener_window = GetDomWindow();
  ASSERT_TRUE(opener_frame);
  ASSERT_TRUE(opener_window);
  ASSERT_TRUE(initial_opener_document->IsInitialEmptyDocument());

  auto pip_page_holder = CreatePictureInPicturePage(kOrigin, opener_window);
  Document& pip_document = pip_page_holder->GetDocument();
  pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(WasPlayerDestroyed());
  EXPECT_EQ(opener_frame, Media()->LocalFrameForPlayer());
  EXPECT_EQ(opener_window, Media()->GetExecutionContextForPlayer());

  // Simulate committing a same-origin document in the opener frame that reuses
  // the existing LocalDOMWindow while shutting down the initial empty Document.
  opener_frame->ForceSynchronousDocumentInstall(
      AtomicString("text/html"), SegmentedBuffer(), KURL(kOrigin));
  opener_window->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::CreateFromString(kOrigin));
  Document* new_opener_document = opener_window->document();
  ASSERT_NE(initial_opener_document, new_opener_document);
  ASSERT_EQ(nullptr, initial_opener_document->GetExecutionContext());
  ASSERT_EQ(nullptr, initial_opener_document->GetFrame());

  // The player remains active and still uses the opener window and frame.
  EXPECT_FALSE(WasPlayerDestroyed());
  EXPECT_EQ(opener_frame, Media()->LocalFrameForPlayer());
  EXPECT_EQ(opener_window, Media()->GetExecutionContextForPlayer());

  // Clearing `Frame::Opener()` (e.g. `pipWindow.opener = null`) must not break
  // moving back to the true Document Picture-in-Picture owner window.
  pip_document.GetFrame()->SetOpener(nullptr);
  new_opener_document->adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(WasPlayerDestroyed());
  EXPECT_EQ(opener_frame, Media()->LocalFrameForPlayer());
  EXPECT_EQ(opener_window, Media()->GetExecutionContextForPlayer());

  // Moving back into the Picture-in-Picture document continues to preserve the
  // player, and destroying the opener window still tears it down.
  pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(WasPlayerDestroyed());
  EXPECT_EQ(opener_frame, Media()->LocalFrameForPlayer());
  EXPECT_EQ(opener_window, Media()->GetExecutionContextForPlayer());

  opener_window->FrameDestroyed();
  EXPECT_TRUE(WasPlayerDestroyed());
}

TEST_P(HTMLMediaElementTest,
       DestroyMediaPlayerWhenFrameOpenerIsRetargetedToNonOwner) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  // Simulate a PiP document legitimately owned by `real_owner_holder`, while
  // script retargets `pip_document`'s `Frame::Opener()` to `Media()`'s frame
  // (e.g. a subframe or unrelated popup calling `window.open('', pip.name)`).
  auto real_owner_holder =
      CreatePageWithSecurityOrigin(kOrigin, /*is_picture_in_picture=*/false);
  auto pip_holder = CreatePictureInPicturePage(
      kOrigin, real_owner_holder->GetDocument().domWindow());
  Document& pip_document = pip_holder->GetDocument();
  pip_document.GetFrame()->SetOpener(Media()->GetDocument().GetFrame());

  pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(pip_document.GetFrame(), Media()->LocalFrameForPlayer());
  EXPECT_EQ(pip_document.GetExecutionContext(),
            Media()->GetExecutionContextForPlayer());
}

TEST_P(HTMLMediaElementTest,
       DestroyMediaPlayerWhenLeavingPictureInPictureToNonOwner) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  auto pip_holder = CreatePictureInPicturePage(kOrigin, GetDomWindow());
  Document& pip_document = pip_holder->GetDocument();
  pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  ASSERT_FALSE(WasPlayerDestroyed());

  // Moving out of PiP to a non-owner whose Frame::Opener() was retargeted must
  // destroy the player.
  auto other_holder =
      CreatePageWithSecurityOrigin(kOrigin, /*is_picture_in_picture=*/false);
  pip_document.GetFrame()->SetOpener(other_holder->GetDocument().GetFrame());
  other_holder->GetDocument().adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(other_holder->GetDocument().GetFrame(),
            Media()->LocalFrameForPlayer());
}

TEST_P(HTMLMediaElementTest,
       DestroyMediaPlayerWhenLeavingPictureInPictureAfterOwnerMismatch) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  Document& opener_document = dummy_page_holder_->GetDocument();
  LocalDOMWindow* opener_window = GetDomWindow();
  auto pip_holder =
      CreatePageWithSecurityOrigin(kOrigin, /*is_picture_in_picture=*/true);
  Document& pip_document = pip_holder->GetDocument();
  auto* pip_controller = test::SetDocumentPictureInPictureOwnerForTesting(
      pip_document, opener_window);
  pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  ASSERT_FALSE(WasPlayerDestroyed());

  // Returning to the original opener when `GetDocumentPictureInPictureOwner()`
  // no longer matches must not reuse the player even though `OpenerWindow()`
  // and `Frame::Opener()` still match.
  pip_controller->SetDocumentPictureInPictureOwner(nullptr);
  opener_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(opener_document.GetFrame(), Media()->LocalFrameForPlayer());
}

TEST_P(HTMLMediaElementTest,
       DestroyMediaPlayerWhenSwitchingBetweenPictureInPictureDocuments) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  Document* initial_opener_document = &Media()->GetDocument();
  LocalFrame* opener_frame = initial_opener_document->GetFrame();
  LocalDOMWindow* opener_window = GetDomWindow();
  auto first_pip_holder = CreatePictureInPicturePage(kOrigin, opener_window);
  Document& first_pip_document = first_pip_holder->GetDocument();
  first_pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  ASSERT_FALSE(WasPlayerDestroyed());

  // Replace the initial empty document in the opener frame while reusing its
  // window, then move the element into a second Picture-in-Picture document
  // whose `Frame::Opener()` was retargeted to the first PiP frame.
  opener_frame->ForceSynchronousDocumentInstall(
      AtomicString("text/html"), SegmentedBuffer(), KURL(kOrigin));
  opener_window->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::CreateFromString(kOrigin));
  ASSERT_EQ(nullptr, initial_opener_document->GetExecutionContext());

  auto second_pip_holder =
      CreatePictureInPicturePage(kOrigin, opener_window,
                                 /*with_mock_player=*/true);
  Document& second_pip_document = second_pip_holder->GetDocument();
  second_pip_document.GetFrame()->SetOpener(first_pip_document.GetFrame());
  second_pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(second_pip_document.GetFrame(), Media()->LocalFrameForPlayer());
  EXPECT_EQ(second_pip_document.GetExecutionContext(),
            Media()->GetExecutionContextForPlayer());
}

TEST_P(
    HTMLMediaElementTest,
    DestroyMediaPlayerWhenInitialDocumentIsPictureInPictureAndMovingToPictureInPicture) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  MoveElementAndTestPlayerDestruction(
      "https://a.com", "https://a.com",
      /*should_destroy=*/true,
      /*is_new_document_picture_in_picture=*/true,
      /*is_old_document_picture_in_picture=*/true,
      /*is_new_document_opener=*/false,
      /*is_old_document_opener=*/true);
}

TEST_P(HTMLMediaElementTest,
       DoNotReuseMediaPlayerWhenPictureInPictureIsInBackForwardCache) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  auto bfcache_pip_holder = CreatePictureInPicturePage(kOrigin, GetDomWindow());
  Document& bfcache_pip_document = bfcache_pip_holder->GetDocument();
  bfcache_pip_document.domWindow()->SetIsInBackForwardCache(true);

  bfcache_pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(bfcache_pip_document.GetFrame(), Media()->LocalFrameForPlayer());
  EXPECT_EQ(bfcache_pip_document.GetExecutionContext(),
            Media()->GetExecutionContextForPlayer());
  bfcache_pip_document.domWindow()->SetIsInBackForwardCache(false);
}

TEST_P(HTMLMediaElementTest,
       DoNotReuseMediaPlayerWhenOpenerIsInBackForwardCache) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  LocalDOMWindow* opener_window = GetDomWindow();
  auto pip_holder = CreatePictureInPicturePage(kOrigin, opener_window);
  Document& pip_document = pip_holder->GetDocument();
  opener_window->SetIsInBackForwardCache(true);

  pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(pip_document.GetFrame(), Media()->LocalFrameForPlayer());
  EXPECT_EQ(pip_document.GetExecutionContext(),
            Media()->GetExecutionContextForPlayer());
  opener_window->SetIsInBackForwardCache(false);
}

TEST_P(HTMLMediaElementTest,
       OpenerContextUnavailableWhenObservedOpenerEntersBackForwardCache) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);

  LocalDOMWindow* opener_window = GetDomWindow();
  auto pip_holder = CreatePictureInPicturePage(kOrigin, opener_window);
  pip_holder->GetDocument().adoptNode(Media(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(opener_window, Media()->GetExecutionContextForPlayer());

  // Entering BFCache during a PiP close race must not crash; player context and
  // frame become unavailable and starting a load fails cleanly.
  opener_window->SetIsInBackForwardCache(true);
  EXPECT_EQ(nullptr, Media()->GetExecutionContextForPlayer());
  EXPECT_EQ(nullptr, Media()->LocalFrameForPlayer());
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  EXPECT_EQ(nullptr, Media()->GetWebMediaPlayer());
  ASSERT_TRUE(Media()->error());
  EXPECT_EQ(MediaError::kMediaErrSrcNotSupported, Media()->error()->code());
  opener_window->SetIsInBackForwardCache(false);
}

TEST_P(HTMLMediaElementTest,
       DetachOpenerObserverWhileIteratingOpenerObservers) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  LocalFrame* opener_frame = Media()->GetDocument().GetFrame();
  LocalDOMWindow* opener_window = GetDomWindow();
  auto pip_holder = CreatePictureInPicturePage(kOrigin, opener_window);
  pip_holder->GetDocument().adoptNode(Media(), ASSERT_NO_EXCEPTION);
  ASSERT_FALSE(WasPlayerDestroyed());
  ASSERT_EQ(opener_frame, Media()->LocalFrameForPlayer());

  // Moving the element to an unrelated document while the opener's observer
  // list is being iterated calls `OpenerContextObserver::Detach()`, which must
  // not mutate the opener's observer list mid-iteration; a subsequent opener
  // shutdown must then ignore the detached observer.
  auto other_holder =
      CreatePageWithSecurityOrigin(kOrigin, /*is_picture_in_picture=*/false);
  Document& other_document = other_holder->GetDocument();
  auto* reentrant_observer =
      MakeGarbageCollected<AdoptOnLifecycleStateChangeObserver>(
          opener_window, &other_document, Media());
  opener_window->SetLifecycleState(mojom::blink::FrameLifecycleState::kPaused);
  EXPECT_TRUE(reentrant_observer->ran());
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(other_document.GetFrame(), Media()->LocalFrameForPlayer());
  EXPECT_EQ(other_document.GetExecutionContext(),
            Media()->GetExecutionContextForPlayer());

  opener_window->FrameDestroyed();
}

TEST_P(HTMLMediaElementTest,
       DetachFromOpenerWhenPictureInPictureContextIsDestroyed) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);

  LocalFrame* opener_frame = Media()->GetDocument().GetFrame();
  LocalDOMWindow* opener_window = GetDomWindow();
  HTMLMediaElement* pip_element =
      CreateMediaElement(dummy_page_holder_->GetDocument());
  auto closing_pip_holder = CreatePictureInPicturePage(kOrigin, opener_window);
  Document& closing_pip_document = closing_pip_holder->GetDocument();
  closing_pip_document.adoptNode(pip_element, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(opener_frame, pip_element->LocalFrameForPlayer());
  EXPECT_EQ(opener_window, pip_element->GetExecutionContextForPlayer());

  closing_pip_document.GetFrame()->ForciblyPurgeV8Memory();
  EXPECT_EQ(closing_pip_document.GetFrame(),
            pip_element->LocalFrameForPlayer());
  opener_window->FrameDestroyed();
}

TEST_P(HTMLMediaElementTest,
       DoNotReuseMediaPlayerWhenPictureInPictureContextIsDestroyed) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();

  auto destroyed_pip_holder =
      CreatePictureInPicturePage(kOrigin, GetDomWindow());
  Document& destroyed_pip_document = destroyed_pip_holder->GetDocument();
  destroyed_pip_document.GetFrame()->ForciblyPurgeV8Memory();
  ASSERT_TRUE(destroyed_pip_document.domWindow()->IsContextDestroyed());

  destroyed_pip_document.adoptNode(Media(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_EQ(destroyed_pip_document.GetFrame(), Media()->LocalFrameForPlayer());
  EXPECT_EQ(destroyed_pip_document.GetExecutionContext(),
            Media()->GetExecutionContextForPlayer());
}

TEST_P(HTMLMediaElementTest,
       DoNotReuseMediaPlayerWhenOpenerContextIsDestroyed) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);
  constexpr const char* kOrigin = "https://a.com";
  SetSecurityOrigin(kOrigin);

  LocalFrame* opener_frame = Media()->GetDocument().GetFrame();
  LocalDOMWindow* opener_window = GetDomWindow();
  opener_frame->ForciblyPurgeV8Memory();
  ASSERT_TRUE(opener_window->IsContextDestroyed());

  HTMLMediaElement* post_purge_element =
      CreateMediaElement(dummy_page_holder_->GetDocument());
  auto active_pip_holder = CreatePictureInPicturePage(kOrigin, opener_window);
  Document& active_pip_document = active_pip_holder->GetDocument();
  active_pip_document.adoptNode(post_purge_element, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(active_pip_document.GetFrame(),
            post_purge_element->LocalFrameForPlayer());
  EXPECT_EQ(active_pip_document.GetExecutionContext(),
            post_purge_element->GetExecutionContextForPlayer());
}

// A document move that doesn't keep the player (same-origin without
// kDocumentPictureInPictureAPI) re-runs the load algorithm. The HTML spec
// does not treat a cross-document move as a pause trigger, so the element
// must remain unpaused. Verify the script-visible state (paused IDL attribute
// and the :paused / :playing pseudo-classes) is preserved.
TEST_P(HTMLMediaElementTest,
       PseudoClassesAndPausedStatePreservedAfterDocumentMove) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(false);

  const char* origin = "https://a.com";
  SetSecurityOrigin(origin);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  ASSERT_FALSE(Media()->paused());
  ASSERT_TRUE(Media()->matches(AtomicString(":playing")));
  ASSERT_FALSE(Media()->matches(AtomicString(":paused")));

  auto new_dummy_page_holder =
      CreatePageWithSecurityOrigin(origin, /*is_picture_in_picture=*/false);
  new_dummy_page_holder->GetDocument().body()->AppendChild(Media());

  EXPECT_FALSE(Media()->paused());
  EXPECT_TRUE(Media()->matches(AtomicString(":playing")));
  EXPECT_FALSE(Media()->matches(AtomicString(":paused")));
}

// Moving a playing element to a new document must route the playback restore
// through PlayInternal(), which schedules a "play" event. Verifying that the
// event fires confirms the canonical state transition ran.
//
// The element is inserted into both documents' trees so that RemovedFrom()
// fires on the move and OnRemovedFromDocumentTimerFired() observes the
// element as connected to the destination document, exercising the realistic
// flow that the companion isConnected() guard depends on.
TEST_P(HTMLMediaElementTest, PlayEventFiredAfterDocumentMoveOfPlayingElement) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(false);

  const char* origin = "https://a.com";
  SetSecurityOrigin(origin);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  ASSERT_FALSE(Media()->paused());

  auto* play_listener = MakeGarbageCollected<EventCountingListener>();
  Media()->addEventListener(event_type_names::kPlay, play_listener);

  auto new_dummy_page_holder = CreatePageWithSecurityOrigin(
      origin, /*is_picture_in_picture=*/false, /*with_mock_player=*/true);
  new_dummy_page_holder->GetDocument().body()->AppendChild(Media());
  test::RunPendingTasks();

  EXPECT_GE(play_listener->count(), 1);
}

// The companion to the test above: a cross-document move is not a pause
// trigger, so no "pause" event must fire on the element even though the
// implementation tears down the player and re-runs the load algorithm.
//
// Inserting the element into both documents' trees is what makes the test
// realistic: RemovedFrom() fires on removal from the old document and
// schedules OnRemovedFromDocumentTimer; the isConnected() guard in that
// timer must observe the element as still connected to the destination
// document and skip its PauseInternal() call.
TEST_P(HTMLMediaElementTest,
       PauseEventNotFiredAfterDocumentMoveOfPlayingElement) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(false);

  const char* origin = "https://a.com";
  SetSecurityOrigin(origin);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  ASSERT_FALSE(Media()->paused());

  auto* pause_listener = MakeGarbageCollected<EventCountingListener>();
  Media()->addEventListener(event_type_names::kPause, pause_listener);

  auto new_dummy_page_holder = CreatePageWithSecurityOrigin(
      origin, /*is_picture_in_picture=*/false, /*with_mock_player=*/true);
  new_dummy_page_holder->GetDocument().body()->AppendChild(Media());
  test::RunPendingTasks();

  EXPECT_EQ(pause_listener->count(), 0);
}

// Moving an already paused element must not silently flip the IDL paused
// attribute back to false. Only elements that were playing at the time of the
// move should be re-played; paused elements stay paused.
TEST_P(HTMLMediaElementTest, PausedElementStaysPausedAfterDocumentMove) {
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(false);

  const char* origin = "https://a.com";
  SetSecurityOrigin(origin);
  Media()->GetDocument().body()->AppendChild(Media());
  WaitForPlayer();
  Media()->pause();
  ASSERT_TRUE(Media()->paused());

  auto* play_listener = MakeGarbageCollected<EventCountingListener>();
  Media()->addEventListener(event_type_names::kPlay, play_listener);

  auto new_dummy_page_holder = CreatePageWithSecurityOrigin(
      origin, /*is_picture_in_picture=*/false, /*with_mock_player=*/true);
  new_dummy_page_holder->GetDocument().body()->AppendChild(Media());
  test::RunPendingTasks();

  EXPECT_TRUE(Media()->paused());
  EXPECT_EQ(play_listener->count(), 0);
}

TEST_P(HTMLMediaElementTest, PlayedWithoutUserActivation) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(false));
  Media()->Play();
}

TEST_P(HTMLMediaElementTest, RequestPlay_UserTriggered) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // It should just play directly when triggered by the user.
  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(testing::_));
  EXPECT_CALL(*MockMediaPlayer(), Paused()).WillRepeatedly(Return(true));
  EXPECT_CALL(*MockMediaPlayer(), Play());
  SimulateRequestPlay(Media(), /*triggered_by_user=*/true);

  // The frame should be granted transient user activation.
  EXPECT_TRUE(LocalFrame::HasTransientUserActivation(
      Media()->GetDocument().GetFrame()));
}

TEST_P(HTMLMediaElementTest, RequestPlay_SystemTriggered) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // It should call UnlockBackgroundPlayback when triggered by the system.
  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(testing::_));
  EXPECT_CALL(*MockMediaPlayer(), UnlockBackgroundPlayback());
  EXPECT_CALL(*MockMediaPlayer(), Paused()).WillRepeatedly(Return(true));
  EXPECT_CALL(*MockMediaPlayer(), Play());
  SimulateRequestPlay(Media(), /*triggered_by_user=*/false);

  // The frame should NOT be granted transient user activation.
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(
      Media()->GetDocument().GetFrame()));
}

TEST_P(HTMLMediaElementTest, RequestPause_UserTriggered) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(), Paused()).WillRepeatedly(Return(false));
  EXPECT_CALL(*MockMediaPlayer(),
              Pause(WebMediaPlayer::PauseReason::kPauseRequestedByUser));
  SimulateRequestPause(Media(), /*triggered_by_user=*/true);

  // The frame should NOT be granted transient user activation even when
  // triggered by the user.
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(
      Media()->GetDocument().GetFrame()));
}

TEST_P(HTMLMediaElementTest, RequestPause_SystemTriggered) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(), Paused()).WillRepeatedly(Return(false));
  EXPECT_CALL(*MockMediaPlayer(),
              Pause(WebMediaPlayer::PauseReason::kPauseRequestedInternally));
  SimulateRequestPause(Media(), /*triggered_by_user=*/false);

  // The frame should NOT be granted transient user activation.
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(
      Media()->GetDocument().GetFrame()));
}

TEST_P(HTMLMediaElementTest, RequestSeek_Seekable) {
  EXPECT_CALL(*MockMediaPlayer(), Duration()).WillRepeatedly(Return(30.0));
  EXPECT_CALL(*MockMediaPlayer(), CurrentTime()).WillRepeatedly(Return(15.0));
  WebTimeRanges seekable(0.0, 30.0);
  EXPECT_CALL(*MockMediaPlayer(), Seekable()).WillRepeatedly(Return(seekable));

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  ASSERT_EQ(15.0, Media()->currentTime());

  EXPECT_CALL(*MockMediaPlayer(), Seek(20.0));
  SimulateRequestSeekTo(Media(), base::Seconds(20));
  EXPECT_EQ(20.0, Media()->currentTime());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), Duration()).WillRepeatedly(Return(30.0));
  EXPECT_CALL(*MockMediaPlayer(), Seekable()).WillRepeatedly(Return(seekable));

  EXPECT_CALL(*MockMediaPlayer(), Seek(25.0));
  SimulateRequestSeekForward(Media(), base::Seconds(5));
  EXPECT_EQ(25.0, Media()->currentTime());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), Duration()).WillRepeatedly(Return(30.0));
  EXPECT_CALL(*MockMediaPlayer(), Seekable()).WillRepeatedly(Return(seekable));

  // Seeking forward past duration clamps to duration.
  EXPECT_CALL(*MockMediaPlayer(), Seek(30.0));
  SimulateRequestSeekForward(Media(), base::Seconds(10));
  EXPECT_EQ(30.0, Media()->currentTime());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), Duration()).WillRepeatedly(Return(30.0));
  EXPECT_CALL(*MockMediaPlayer(), Seekable()).WillRepeatedly(Return(seekable));

  EXPECT_CALL(*MockMediaPlayer(), Seek(10.0));
  SimulateRequestSeekBackward(Media(), base::Seconds(20));
  EXPECT_EQ(10.0, Media()->currentTime());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());
  EXPECT_CALL(*MockMediaPlayer(), Duration()).WillRepeatedly(Return(30.0));
  EXPECT_CALL(*MockMediaPlayer(), Seekable()).WillRepeatedly(Return(seekable));

  // Seeking backward past 0 clamps to 0.
  EXPECT_CALL(*MockMediaPlayer(), Seek(0.0));
  SimulateRequestSeekBackward(Media(), base::Seconds(15));
  EXPECT_EQ(0.0, Media()->currentTime());
  testing::Mock::VerifyAndClearExpectations(MockMediaPlayer());

  // Seeking to a TimeDelta that rounds slightly above duration() (e.g. from
  // ChunkDemuxer::SetDuration rounding to nearest microsecond) clamps to
  // duration().
  const double unaligned_duration = 20.0 / 3.0;
  const base::TimeDelta rounded_up_duration = base::Microseconds(6666667);
  ASSERT_GT(rounded_up_duration.InSecondsF(), unaligned_duration);
  WebTimeRanges unaligned_seekable(0.0, unaligned_duration);
  EXPECT_CALL(*MockMediaPlayer(), Duration())
      .WillRepeatedly(Return(unaligned_duration));
  EXPECT_CALL(*MockMediaPlayer(), Seekable())
      .WillRepeatedly(Return(unaligned_seekable));
  Media()->DurationChanged(unaligned_duration, /*request_seek=*/false);
  EXPECT_CALL(*MockMediaPlayer(), Seek(unaligned_duration));
  SimulateRequestSeekTo(Media(), rounded_up_duration);
  EXPECT_EQ(unaligned_duration, Media()->currentTime());
}

TEST_P(HTMLMediaElementTest, RequestSeek_EmptySeekableRanges) {
  EXPECT_CALL(*MockMediaPlayer(), Duration()).WillRepeatedly(Return(30.0));
  EXPECT_CALL(*MockMediaPlayer(), CurrentTime()).WillRepeatedly(Return(15.0));
  EXPECT_CALL(*MockMediaPlayer(), Seekable())
      .WillRepeatedly(Return(WebTimeRanges()));

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  ASSERT_EQ(15.0, Media()->currentTime());

  EXPECT_CALL(*MockMediaPlayer(), Seek(_)).Times(0);
  SimulateRequestSeekTo(Media(), base::Seconds(20));
  SimulateRequestSeekTo(Media(), base::Seconds(0));
  SimulateRequestSeekForward(Media(), base::Seconds(5));
  SimulateRequestSeekBackward(Media(), base::Seconds(5));
  EXPECT_EQ(15.0, Media()->currentTime());
}

TEST_P(HTMLMediaElementTest, RequestSeek_FiniteStreamingZeroRange) {
  EXPECT_CALL(*MockMediaPlayer(), Duration()).WillRepeatedly(Return(30.0));
  EXPECT_CALL(*MockMediaPlayer(), CurrentTime()).WillRepeatedly(Return(15.0));
  // Non-seekable finite streaming media returns a single [0.0, 0.0] range.
  EXPECT_CALL(*MockMediaPlayer(), Seekable())
      .WillRepeatedly(Return(WebTimeRanges(0.0, 0.0)));

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  ASSERT_EQ(15.0, Media()->currentTime());

  EXPECT_CALL(*MockMediaPlayer(), Seek(_)).Times(0);
  SimulateRequestSeekTo(Media(), base::Seconds(20));
  SimulateRequestSeekTo(Media(), base::Seconds(0));
  SimulateRequestSeekForward(Media(), base::Seconds(5));
  SimulateRequestSeekBackward(Media(), base::Seconds(5));
  SimulateRequestSeekBackward(Media(), base::Seconds(20));
  EXPECT_EQ(15.0, Media()->currentTime());
}

TEST_P(HTMLMediaElementTest, PlayedWithUserActivation) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);

  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(false));
  Media()->Play();
}

TEST_P(HTMLMediaElementTest, PlayedWithUserActivationAndHighMediaEngagement) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  SimulateHighMediaEngagement();
  test::RunPendingTasks();

  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);

  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(true));
  Media()->Play();
}

TEST_P(HTMLMediaElementTest, PlayedWithUserActivationBeforeLoad) {
  LocalFrame::NotifyUserActivation(
      Media()->GetDocument().GetFrame(),
      mojom::UserActivationNotificationType::kTest);

  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(_))
      .Times(0);
  Media()->Play();
}

TEST_P(HTMLMediaElementTest, CanFreezeWithoutMediaPlayerAttached) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(false));
  Media()->Play();

  ResetWebMediaPlayer();
  EXPECT_FALSE(Media()->GetWebMediaPlayer());
  EXPECT_TRUE(MediaIsPlaying());

  // Freeze with auto resume.
  MediaContextLifecycleStateChanged(mojom::blink::FrameLifecycleState::kFrozen);

  EXPECT_FALSE(MediaIsPlaying());
}

TEST_P(HTMLMediaElementTest, CanFreezeWithMediaPlayerAttached) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  EXPECT_CALL(*MockMediaPlayer(),
              SetWasPlayedWithUserActivationAndHighMediaEngagement(false));
  EXPECT_CALL(*MockMediaPlayer(), OnFrozen());
  Media()->Play();

  EXPECT_TRUE(Media()->GetWebMediaPlayer());
  EXPECT_TRUE(MediaIsPlaying());

  // Freeze with auto resume.
  MediaContextLifecycleStateChanged(mojom::blink::FrameLifecycleState::kFrozen);

  EXPECT_FALSE(MediaIsPlaying());
}

TEST_P(HTMLMediaElementTest, MoveToAnotherDocument) {
  auto* second_document =
      dummy_page_holder_->GetDocument().implementation().createHTMLDocument();

  // The second document is not active. When Media() is moved over, it triggers
  // a call to HTMLMediaElement::ShouldShowControls. This should not violate any
  // DCHECKs.
  second_document->body()->AppendChild(Media());

  // Destroying the first document should not cause anything unusual to happen.
  dummy_page_holder_.reset();

  EXPECT_FALSE(ControlsVisible());
}

TEST_P(HTMLMediaElementTest, LoadingFailsAfterContextDestruction) {
  // Ensure the media element throws an error if loading is attempted after V8
  // memory is purged (which destroys the element's execution context).

  constexpr char kOrigin[] = "https://a.com";
  SetSecurityOrigin(kOrigin);
  WaitForPlayer();
  auto new_dummy_page_holder =
      CreatePageWithSecurityOrigin(kOrigin, /*is_picture_in_picture=*/false);
  EXPECT_FALSE(WasPlayerDestroyed());

  LocalFrame* frame = Media()->LocalFrameForPlayer();
  ASSERT_TRUE(frame);
  frame->ForciblyPurgeV8Memory();
  test::RunPendingTasks();
  EXPECT_TRUE(WasPlayerDestroyed());
  EXPECT_FALSE(Media()->error());

  Media()->load();
  test::RunPendingTasks();
  EXPECT_TRUE(Media()->error());
}

TEST_P(HTMLMediaElementTest, VideoVisibilityTrackerDetachedOnPause) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  video->GetDocument().body()->AppendChild(video);
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);

  // Pause the video, and verify that the visibility tracker has been detached.
  video->pause();
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
}

TEST_P(HTMLMediaElementTest, VideoVisibilityTrackerDetachedOnEnded) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  video->GetDocument().body()->AppendChild(video);
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);

  MockWebMediaPlayer* mock_wmpi =
      reinterpret_cast<MockWebMediaPlayer*>(video->GetWebMediaPlayer());
  ASSERT_NE(mock_wmpi, nullptr);

  // Advance current time to duration, and verify that the visibility tracker
  // has been detached.
  testing::Mock::VerifyAndClearExpectations(mock_wmpi);
  EXPECT_CALL(*mock_wmpi, CurrentTime())
      .WillRepeatedly(Return(video->duration()));
  EXPECT_CALL(*mock_wmpi, IsEnded()).WillRepeatedly(Return(true));
  EXPECT_TRUE(video->ended());
  TimeChanged();
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
}

TEST_P(HTMLMediaElementTest, VideoVisibilityTrackerDetachedOnContextDestroyed) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  video->GetDocument().body()->AppendChild(video);
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);

  // Destroy context, and verify that the visibility tracker has been detached.
  ContextDestroyed();
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
}

TEST_P(HTMLMediaElementTest, VideoVisibilityTrackerDetachedOnRemovedFrom) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);

  // Remove video, and verify that the visibility tracker has been detached.
  NonThrowableExceptionState should_not_throw;
  video->remove(should_not_throw);
  test::RunPendingTasks();

  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
}

TEST_P(HTMLMediaElementTest,
       VideoVisibilityTrackerDetachedOnWebMediaPlayerCleared) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  video->Play();
  EXPECT_TRUE(video->GetWebMediaPlayer());
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);

  // Clear media player, and verify that the visibility tracker has been
  // detached.
  ClearMediaPlayer();
  EXPECT_FALSE(Media()->GetWebMediaPlayer());
  EXPECT_TRUE(MediaIsPlaying());
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
}

TEST_P(HTMLMediaElementTest,
       VideoVisibilityTrackerInsertingPlayingVideoReusesTracker) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(AtomicString("http://example.com/foo.mp4"));
  test::RunPendingTasks();

  MockWebMediaPlayer* mock_wmpi =
      reinterpret_cast<MockWebMediaPlayer*>(video->GetWebMediaPlayer());
  ASSERT_NE(mock_wmpi, nullptr);
  EXPECT_CALL(*mock_wmpi, CurrentTime())
      .WillRepeatedly(Return(video->duration() / 2));
  EXPECT_CALL(*mock_wmpi, IsEnded()).WillRepeatedly(Return(false));

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  video->Play();
  ASSERT_NE(video->visibility_tracker_for_tests(), nullptr);
  ASSERT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  const auto* tracker_before_append = video->visibility_tracker_for_tests();

  // Create div and append video element to it.
  video->GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id='container' style='width:200px; height:200px;'></div>");
  video->GetDocument()
      .body()
      ->getElementById(AtomicString("container"))
      ->AppendChild(video);

  ASSERT_NE(video->visibility_tracker_for_tests(), nullptr);
  ASSERT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  const auto* tracker_after_append = video->visibility_tracker_for_tests();

  // Ensure that tracker is re-used.
  EXPECT_EQ(tracker_before_append, tracker_after_append);
}

TEST_P(HTMLMediaElementTest,
       VideoVisibilityTrackerStatusUpdatedOnVideoEnterAndExitFullscreen) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  video->Play();
  EXPECT_TRUE(video->GetWebMediaPlayer());
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_FALSE(video->IsFullscreen());
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Simulate enter fullscreen, and verify that: the visibility tracker has been
  // detached and, the fullscreen change event listener is not removed.
  SimulateEnterFullscreen(video);
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Simulate exit fullscreen, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener is not removed.
  SimulateExitFullscreen(video);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));
}

TEST_P(HTMLMediaElementTest,
       VideoVisibilityTrackerStatusUpdatedOnAnyElementEnterAndExitFullscreen) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());

  video->GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id='fullscreen-div' style='width:200px; height:200px;'></div>");
  Element* fullscreen_div = video->GetDocument().body()->getElementById(
      AtomicString("fullscreen-div"));
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);
  EXPECT_EQ(nullptr, Fullscreen::FullscreenElementFrom(video->GetDocument()));

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  video->Play();
  EXPECT_TRUE(video->GetWebMediaPlayer());
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Simulate enter fullscreen on fullscreen_div, and verify that: the
  // visibility tracker has been detached and, the fullscreen change event
  // listener is not removed.
  SimulateEnterFullscreen(fullscreen_div);
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Simulate exit fullscreen on fullscreen_div, and verify that: the visibility
  // tracker has been attached and, the fullscreen change event listener is not
  // removed.
  SimulateExitFullscreen(fullscreen_div);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));
}

TEST_P(HTMLMediaElementTest,
       VideoVisibilityTrackerDetachedOnEnterFullscreenAfterVideoPauseThenPlay) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // Play video, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener has been registered.
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Pause video, and verify that: the visibility tracker has been
  // detached and, the fullscreen change event listener is not removed.
  video->pause();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Play video once again, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener is not removed.
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Simulate enter fullscreen, and verify that: the visibility tracker has been
  // detached and, the fullscreen change event listener is not removed.
  SimulateEnterFullscreen(video);
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Simulate exit fullscreen, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener is not removed.
  SimulateExitFullscreen(video);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));
}

TEST_P(
    HTMLMediaElementTest,
    VideoVisibilityTrackerDetachedOnEntereFullscreenAfterInsertingPlayingVideo) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(AtomicString("http://example.com/foo.mp4"));
  test::RunPendingTasks();

  MockWebMediaPlayer* mock_wmpi =
      reinterpret_cast<MockWebMediaPlayer*>(video->GetWebMediaPlayer());
  ASSERT_NE(mock_wmpi, nullptr);
  EXPECT_CALL(*mock_wmpi, CurrentTime())
      .WillRepeatedly(Return(video->duration() / 2));
  EXPECT_CALL(*mock_wmpi, IsEnded()).WillRepeatedly(Return(false));

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // Play video, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener has been registered.
  video->Play();
  ASSERT_NE(video->visibility_tracker_for_tests(), nullptr);
  ASSERT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  const auto* tracker_before_append = video->visibility_tracker_for_tests();
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         tracker_before_append));

  // Create a div and append the video element to it.
  video->GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id='container' style='width:200px; height:200px;'></div>");
  video->GetDocument()
      .body()
      ->getElementById(AtomicString("container"))
      ->AppendChild(video);

  // Verify that: the visibility tracker has been detached and, the fullscreen
  // change event listener is not removed.
  ASSERT_NE(video->visibility_tracker_for_tests(), nullptr);
  ASSERT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  const auto* tracker_after_append = video->visibility_tracker_for_tests();
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         tracker_after_append));

  // Verify that tracker is re-used.
  EXPECT_EQ(tracker_before_append, tracker_after_append);

  // Simulate enter fullscreen, and verify that: the visibility tracker has been
  // detached and, the fullscreen change event listener is not removed.
  SimulateEnterFullscreen(video);
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         tracker_after_append));

  // Simulate exit fullscreen, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener is not removed.
  SimulateExitFullscreen(video);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         tracker_after_append));
}

TEST_P(
    HTMLMediaElementTest,
    VideoVisibilityTrackerFullScreenEventListenerRemovedOnDidMoveToNewDocument) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(AtomicString("http://example.com/foo.mp4"));
  test::RunPendingTasks();

  MockWebMediaPlayer* mock_wmpi =
      reinterpret_cast<MockWebMediaPlayer*>(video->GetWebMediaPlayer());
  ASSERT_NE(mock_wmpi, nullptr);
  EXPECT_CALL(*mock_wmpi, CurrentTime())
      .WillRepeatedly(Return(video->duration() / 2));
  EXPECT_CALL(*mock_wmpi, IsEnded()).WillRepeatedly(Return(false));

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // Play video, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener has been registered.
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  ASSERT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Remember the old document.
  auto& old_document = video->GetDocument();

  // Create another document and move the video element to it.
  auto* another_document = Document::Create(video->GetDocument());
  another_document->AppendChild(video);

  // Verify that the old and new document are different.
  EXPECT_NE(old_document, *another_document);

  // Verify that for the new document: the visibility tracker has been detached
  // and, the fullscreen change event listener has been removed.
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  ASSERT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_FALSE(HasEventListenerRegistered(video->GetDocument(),
                                          event_type_names::kFullscreenchange,
                                          VideoVisibilityTracker()));

  // Verify that, for the old document, the fullscreen change event listener has
  // been removed.
  EXPECT_FALSE(HasEventListenerRegistered(old_document,
                                          event_type_names::kFullscreenchange,
                                          VideoVisibilityTracker()));
}

TEST_P(HTMLMediaElementTest,
       VideoVisibilityTrackerFullScreenEventListenerRemovedOnRemovedFrom) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // Play video, and verify that: the visibility tracker has been
  // attached and, the fullscreen change event listener has been registered.
  video->Play();
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_TRUE(HasEventListenerRegistered(video->GetDocument(),
                                         event_type_names::kFullscreenchange,
                                         VideoVisibilityTracker()));

  // Remove video, and verify that: the visibility tracker has been
  // detached and, the fullscreen change event listener has been removed.
  NonThrowableExceptionState should_not_throw;
  video->remove(should_not_throw);
  test::RunPendingTasks();
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);
  EXPECT_FALSE(HasEventListenerRegistered(
      video->GetDocument(), event_type_names::kFullscreenchange,
      video->visibility_tracker_for_tests()));
}

TEST_P(HTMLMediaElementTest,
       RequestVisibilityReturnsFalseWhenTrackerDoesNotExist) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  // Request visibility and verify that the returned visibility is false.
  RequestVisibilityWaiter request_visibility_waiter;
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);
  RequestVisibility(request_visibility_waiter.VisibilityCallback());
  request_visibility_waiter.WaitUntilDone();
  EXPECT_FALSE(request_visibility_waiter.MeetsVisibility());
}

TEST_P(HTMLMediaElementTest,
       RequestVisibilityReturnsFalseWhenTrackerIsNotAttached) {
  if (GetParam() != MediaTestParam::kVideo) {
    return;
  }

  auto* video = To<HTMLVideoElement>(Media());
  video->GetDocument().body()->AppendChild(video);
  video->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_EQ(VideoVisibilityTracker(), nullptr);

  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  video->Play();
  EXPECT_TRUE(video->GetWebMediaPlayer());
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_NE(VideoVisibilityTrackerAttachedToDocument(video), nullptr);

  // Clear media player, to cause the visibility tracker to detach.
  ClearMediaPlayer();
  EXPECT_FALSE(Media()->GetWebMediaPlayer());
  EXPECT_TRUE(MediaIsPlaying());
  ASSERT_NE(VideoVisibilityTracker(), nullptr);
  EXPECT_EQ(VideoVisibilityTrackerAttachedToDocument(video), nullptr);

  // Request visibility and verify that the returned visibility is false.
  RequestVisibilityWaiter request_visibility_waiter;
  RequestVisibility(request_visibility_waiter.VisibilityCallback());
  request_visibility_waiter.WaitUntilDone();
  EXPECT_FALSE(request_visibility_waiter.MeetsVisibility());
}

TEST_P(HTMLMediaElementTest, StartVideoWithTrackSelectionFragment) {
  std::string frag_url = "http://example.com/foo.mp4#track=audio2&track=video3";
  EXPECT_CALL(*MockMediaPlayer(), GetSrcAfterRedirects())
      .WillRepeatedly(Return(GURL(frag_url)));
  bool audio_only = GetParam() == MediaTestParam::kAudio;

  EXPECT_CALL(*MockMediaPlayer(), Load(_, _, _, _))
      .Times(1)
      .WillOnce(
          [element = Media(), audio_only](EmptyWebMediaPlayer::LoadType,
                                          const blink::WebMediaPlayerSource&,
                                          EmptyWebMediaPlayer::CorsMode,
                                          bool) -> WebMediaPlayer::LoadTiming {
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio1", media::MediaTrack::AudioKind::kMain, "audio1", "",
                true, 0, true));
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio2", media::MediaTrack::AudioKind::kMain, "audio2", "",
                false, 0, true));
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio3", media::MediaTrack::AudioKind::kMain, "audio3", "",
                false, 0, true));
            if (!audio_only) {
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video1", media::MediaTrack::VideoKind::kMain, "video1", "",
                  true, 0));
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video2", media::MediaTrack::VideoKind::kMain, "video2", "",
                  false, 0));
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video3", media::MediaTrack::VideoKind::kMain, "video3", "",
                  false, 0));
            }
            return WebMediaPlayer::LoadTiming::kImmediate;
          });
  Media()->SetSrc(AtomicString(frag_url.c_str()));
  test::RunPendingTasks();

  uint64_t video_tracks = audio_only ? 0 : 3;
  ASSERT_EQ(3u, Media()->audioTracks().length());
  ASSERT_EQ(video_tracks, Media()->videoTracks().length());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());

  EXPECT_CALL(*MockMediaPlayer(), EnabledAudioTracksChanged(_))
      .WillOnce([](std::optional<WebMediaPlayer::TrackId> tracks) {
        ASSERT_TRUE(tracks.has_value());
        ASSERT_EQ(tracks.value(), "audio2");
      });

  if (!audio_only) {
    EXPECT_CALL(*MockMediaPlayer(), SelectedVideoTrackChanged(_))
        .WillOnce([](std::optional<WebMediaPlayer::TrackId> track) {
          ASSERT_TRUE(track.has_value());
          ASSERT_EQ(track.value(), "video3");
        });
  }

  SetReadyState(HTMLMediaElement::kHaveMetadata);
  test::RunPendingTasks();

  EXPECT_TRUE(Media()->audioTracks().AnonymousIndexedGetter(1)->enabled());
  if (!audio_only) {
    EXPECT_TRUE(Media()->videoTracks().AnonymousIndexedGetter(2)->selected());
  }
}

TEST_P(HTMLMediaElementTest, StartVideoWithInvalidTrackSelection) {
  std::string frag_url = "http://example.com/foo.mp4#track=blahblah";
  EXPECT_CALL(*MockMediaPlayer(), GetSrcAfterRedirects())
      .WillRepeatedly(Return(GURL(frag_url)));
  bool audio_only = GetParam() == MediaTestParam::kAudio;

  EXPECT_CALL(*MockMediaPlayer(), Load(_, _, _, _))
      .Times(1)
      .WillOnce(
          [element = Media(), audio_only](EmptyWebMediaPlayer::LoadType,
                                          const blink::WebMediaPlayerSource&,
                                          EmptyWebMediaPlayer::CorsMode,
                                          bool) -> WebMediaPlayer::LoadTiming {
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio1", media::MediaTrack::AudioKind::kMain, "audio1", "",
                true, 0, true));
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio2", media::MediaTrack::AudioKind::kMain, "audio2", "",
                false, 0, true));
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio3", media::MediaTrack::AudioKind::kMain, "audio3", "",
                false, 0, true));
            if (!audio_only) {
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video1", media::MediaTrack::VideoKind::kMain, "video1", "",
                  true, 0));
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video2", media::MediaTrack::VideoKind::kMain, "video2", "",
                  false, 0));
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video3", media::MediaTrack::VideoKind::kMain, "video3", "",
                  false, 0));
            }
            return WebMediaPlayer::LoadTiming::kImmediate;
          });
  Media()->SetSrc(AtomicString(frag_url.c_str()));
  test::RunPendingTasks();

  uint64_t video_tracks = audio_only ? 0 : 3;
  ASSERT_EQ(3u, Media()->audioTracks().length());
  ASSERT_EQ(video_tracks, Media()->videoTracks().length());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());

  EXPECT_CALL(*MockMediaPlayer(), EnabledAudioTracksChanged(_)).Times(0);
  EXPECT_CALL(*MockMediaPlayer(), SelectedVideoTrackChanged(_)).Times(0);

  SetReadyState(HTMLMediaElement::kHaveMetadata);
  test::RunPendingTasks();

  EXPECT_TRUE(Media()->audioTracks().AnonymousIndexedGetter(0)->enabled());
  if (!audio_only) {
    EXPECT_TRUE(Media()->videoTracks().AnonymousIndexedGetter(0)->selected());
  }
}

TEST_P(HTMLMediaElementTest, StartVideoWithDoubleTrackSelection) {
  std::string frag_url = "http://example.com/foo.mp4#track=audio2&track=audio3";
  EXPECT_CALL(*MockMediaPlayer(), GetSrcAfterRedirects())
      .WillRepeatedly(Return(GURL(frag_url)));
  bool audio_only = GetParam() == MediaTestParam::kAudio;

  EXPECT_CALL(*MockMediaPlayer(), Load(_, _, _, _))
      .Times(1)
      .WillOnce(
          [element = Media(), audio_only](EmptyWebMediaPlayer::LoadType,
                                          const blink::WebMediaPlayerSource&,
                                          EmptyWebMediaPlayer::CorsMode,
                                          bool) -> WebMediaPlayer::LoadTiming {
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio1", media::MediaTrack::AudioKind::kMain, "audio1", "",
                true, 0, true));
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio2", media::MediaTrack::AudioKind::kMain, "audio2", "",
                false, 0, true));
            element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
                "audio3", media::MediaTrack::AudioKind::kMain, "audio3", "",
                false, 0, true));
            if (!audio_only) {
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video1", media::MediaTrack::VideoKind::kMain, "video1", "",
                  true, 0));
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video2", media::MediaTrack::VideoKind::kMain, "video2", "",
                  false, 0));
              element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
                  "video3", media::MediaTrack::VideoKind::kMain, "video3", "",
                  false, 0));
            }
            return WebMediaPlayer::LoadTiming::kImmediate;
          });
  Media()->SetSrc(AtomicString(frag_url.c_str()));
  test::RunPendingTasks();

  uint64_t video_tracks = audio_only ? 0 : 3;
  ASSERT_EQ(3u, Media()->audioTracks().length());
  ASSERT_EQ(video_tracks, Media()->videoTracks().length());

  EXPECT_CALL(*MockMediaPlayer(), OnTimeUpdate());

  EXPECT_CALL(*MockMediaPlayer(), EnabledAudioTracksChanged(_))
      .WillOnce([](std::optional<WebMediaPlayer::TrackId> tracks) {
        ASSERT_TRUE(tracks.has_value());
        ASSERT_EQ(tracks.value(), "audio3");
      });
  EXPECT_CALL(*MockMediaPlayer(), SelectedVideoTrackChanged(_)).Times(0);

  SetReadyState(HTMLMediaElement::kHaveMetadata);
  test::RunPendingTasks();

  EXPECT_TRUE(Media()->audioTracks().AnonymousIndexedGetter(2)->enabled());
  if (!audio_only) {
    EXPECT_TRUE(Media()->videoTracks().AnonymousIndexedGetter(0)->selected());
  }
}

// crbug.com/497011407. AddTrack() crashed by invalid UTF-8.
TEST_P(HTMLMediaElementTest, AddTrackCrash) {
  auto* element = Media();
  element->AddTrackForTesting(media::MediaTrack::CreateAudioTrack(
      "audio1", media::MediaTrack::AudioKind::kMain, "label\x80", "lang\x80",
      true, 0));
  if (GetParam() == MediaTestParam::kVideo) {
    element->AddTrackForTesting(media::MediaTrack::CreateVideoTrack(
        "video1", media::MediaTrack::VideoKind::kMain, "label\x80", "lang\x80",
        true, 0));
  }
}

TEST_P(HTMLMediaElementTest, PlayingAndPausedPseudo) {
  // Initially paused.
  EXPECT_TRUE(Media()->matches(AtomicString(":paused")));
  EXPECT_FALSE(Media()->matches(AtomicString(":playing")));

  // Play.
  Media()->Play();
  EXPECT_FALSE(Media()->matches(AtomicString(":paused")));
  EXPECT_TRUE(Media()->matches(AtomicString(":playing")));

  // Pause.
  Media()->pause();
  EXPECT_TRUE(Media()->matches(AtomicString(":paused")));
  EXPECT_FALSE(Media()->matches(AtomicString(":playing")));
}

TEST_P(HTMLMediaElementTest, SeekingPseudo) {
  // Set the element up to be seekable to 0.5.
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  SetReadyState(HTMLMediaElement::kHaveMetadata);
  WebTimeRanges seekable;
  seekable.Add(0, 1.0);
  EXPECT_CALL(*MockMediaPlayer(), Seekable()).WillRepeatedly(Return(seekable));

  // Start seek.
  EXPECT_FALSE(Media()->matches(AtomicString(":seeking")));
  Media()->setCurrentTime(0.5);
  EXPECT_TRUE(Media()->matches(AtomicString(":seeking")));

  // Finish seek.
  SetReadyState(HTMLMediaElement::kHaveCurrentData);
  TimeChanged();
  EXPECT_FALSE(Media()->matches(AtomicString(":seeking")));
}

TEST_P(HTMLMediaElementTest, BufferingAndStalledPseudoTransitions) {
  // Insert the element and some style so that there's a need to recalculate
  // style.
  Media()->GetDocument().body()->AppendChild(Media());
  Media()->GetDocument().head()->SetInnerHTMLWithoutTrustedTypes(
      "<style>:buffering { outline: 1px solid blue } "
      ":stalled { outline: 1px solid green }</style>");
  UpdateLifecyclePhases();

  // Initially neither pseudo-class matches as none of the conditions hold.
  ASSERT_TRUE(Media()->paused());
  ASSERT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkEmpty);
  ASSERT_EQ(Media()->getReadyState(), HTMLMediaElement::kHaveNothing);
  EXPECT_FALSE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());

  // Loading a source and playing makes :buffering match, but not :stalled.
  EXPECT_FALSE(Media()->NeedsStyleRecalc());
  WaitForPlayer();
  ASSERT_FALSE(Media()->paused());
  ASSERT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkLoading);
  ASSERT_EQ(Media()->getReadyState(), HTMLMediaElement::kHaveNothing);
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();

  // Pin networkState to NETWORK_LOADING to prevent it from going to
  // NETWORK_IDLE when the underlying source is fully loaded.
  EXPECT_CALL(*MockMediaPlayer(), GetNetworkState())
      .WillRepeatedly(Return(WebMediaPlayer::kNetworkStateLoading));

  // Advancing readyState to HAVE_CURRENT_DATA and :buffering still matches,
  // with all three conditions at the edge condition.
  EXPECT_CALL(*MockMediaPlayer(), GetReadyState())
      .WillRepeatedly(Return(WebMediaPlayer::kReadyStateHaveCurrentData));
  ReadyStateChanged();
  ASSERT_FALSE(Media()->paused());
  ASSERT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkLoading);
  ASSERT_EQ(Media()->getReadyState(), HTMLMediaElement::kHaveCurrentData);
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
  EXPECT_FALSE(Media()->NeedsStyleRecalc());

  // Trigger :stalled by reporting no loading progress during 10 seconds.
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
  {
    static thread_local base::TimeTicks mock_time_ticks;
    mock_time_ticks = base::TimeTicks::Now();
    base::subtle::ScopedTimeClockOverrides time_override(
        nullptr, []() { return mock_time_ticks; }, nullptr);

    SetPreviousProgressTime();
    EXPECT_CALL(*MockMediaPlayer(), DidLoadingProgress())
        .WillRepeatedly(Return(false));
    mock_time_ticks += base::Seconds(10);
    CallProgressEventTimerFired();
  }
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_TRUE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());

  // Invalidate :buffering and :stalled through paused state.
  Media()->pause();
  EXPECT_FALSE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());
  // Restore paused state.
  Media()->Play();
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_TRUE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());

  // Invalidate :buffering and :stalled through networkState.
  EXPECT_CALL(*MockMediaPlayer(), GetNetworkState())
      .WillRepeatedly(Return(WebMediaPlayer::kNetworkStateIdle));
  NetworkStateChanged();
  EXPECT_FALSE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());
  // Restore networkState.
  EXPECT_CALL(*MockMediaPlayer(), GetNetworkState())
      .WillRepeatedly(Return(WebMediaPlayer::kNetworkStateLoading));
  NetworkStateChanged();
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_TRUE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());

  // Invalidate :buffering and :stalled through readyState.
  EXPECT_CALL(*MockMediaPlayer(), GetReadyState())
      .WillRepeatedly(Return(WebMediaPlayer::kReadyStateHaveFutureData));
  ReadyStateChanged();
  EXPECT_FALSE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());
  // Restore readyState.
  EXPECT_CALL(*MockMediaPlayer(), GetReadyState())
      .WillRepeatedly(Return(WebMediaPlayer::kReadyStateHaveCurrentData));
  ReadyStateChanged();
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_TRUE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());

  // Make :stalled no longer match by reporting loading progress.
  {
    static thread_local base::TimeTicks mock_time_ticks;
    mock_time_ticks = base::TimeTicks::Now();
    base::subtle::ScopedTimeClockOverrides time_override(
        nullptr, []() { return mock_time_ticks; }, nullptr);

    EXPECT_CALL(*MockMediaPlayer(), DidLoadingProgress())
        .WillRepeatedly(Return(true));
    CallProgressEventTimerFired();
  }
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  UpdateLifecyclePhases();
  EXPECT_FALSE(Media()->NeedsStyleRecalc());
}

TEST_P(HTMLMediaElementTest, BufferingAndStalledPseudoClearedByLoad) {
  // Insert the element and some style so that there's a need to recalculate
  // style.
  Media()->GetDocument().body()->AppendChild(Media());
  Media()->GetDocument().head()->SetInnerHTMLWithoutTrustedTypes(
      "<style>:buffering { outline: 1px solid blue } "
      ":stalled { outline: 1px solid green }</style>");
  UpdateLifecyclePhases();

  // Set the states that make :buffering match.
  WaitForPlayer();
  EXPECT_CALL(*MockMediaPlayer(), GetNetworkState())
      .WillRepeatedly(Return(WebMediaPlayer::kNetworkStateLoading));
  EXPECT_CALL(*MockMediaPlayer(), GetReadyState())
      .WillRepeatedly(Return(WebMediaPlayer::kReadyStateHaveCurrentData));
  NetworkStateChanged();
  ReadyStateChanged();
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  UpdateLifecyclePhases();

  // Trigger :stalled by reporting no loading progress during 10 seconds.
  {
    static thread_local base::TimeTicks mock_time_ticks;
    mock_time_ticks = base::TimeTicks::Now();
    base::subtle::ScopedTimeClockOverrides time_override(
        nullptr, []() { return mock_time_ticks; }, nullptr);

    SetPreviousProgressTime();
    EXPECT_CALL(*MockMediaPlayer(), DidLoadingProgress())
        .WillRepeatedly(Return(false));
    mock_time_ticks += base::Seconds(10);
    CallProgressEventTimerFired();
  }
  EXPECT_TRUE(Media()->MatchesBufferingPseudo());
  EXPECT_TRUE(Media()->MatchesStalledPseudo());
  UpdateLifecyclePhases();

  // Invoke the load algorithm and confirm style is invalidated and :buffering
  // and :stalled don't match.
  EXPECT_FALSE(Media()->NeedsStyleRecalc());
  Media()->load();
  EXPECT_TRUE(Media()->NeedsStyleRecalc());
  EXPECT_FALSE(Media()->MatchesBufferingPseudo());
  EXPECT_FALSE(Media()->MatchesStalledPseudo());
}

TEST_P(HTMLMediaElementTest, MutedPseudo) {
  EXPECT_FALSE(Media()->matches(AtomicString(":muted")));

  Media()->setMuted(true);
  EXPECT_TRUE(Media()->matches(AtomicString(":muted")));

  Media()->setMuted(false);
  EXPECT_FALSE(Media()->matches(AtomicString(":muted")));
}

TEST_P(HTMLMediaElementTest, VolumeLockedPseudo) {
  // :volume-locked never matches so this test isn't very interesting:
  EXPECT_FALSE(Media()->matches(AtomicString(":volume-locked")));
}

TEST_P(HTMLMediaElementTest, MediaShouldBeOpaque_MSE) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  // MSE content should never be opaque.
  SetMediaSourceAttachment(base::MakeRefCounted<StubMediaSourceAttachment>());

  // Set some state that would normally make it opaque.
  EXPECT_CALL(*MockMediaPlayer(), WouldTaintOrigin())
      .WillRepeatedly(Return(true));
  SetReadyState(HTMLMediaElement::kHaveNothing);
  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);

  EXPECT_FALSE(MediaShouldBeOpaque());
}

TEST_P(HTMLMediaElementTest, MediaShouldBeOpaque_NetworkState) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  EXPECT_CALL(*MockMediaPlayer(), WouldTaintOrigin())
      .WillRepeatedly(Return(true));

  // SRC content without loading should not be opaque.
  EXPECT_FALSE(MediaShouldBeOpaque());

  // This will kick off loading and increase network state through loading.
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);
  EXPECT_TRUE(MediaShouldBeOpaque());

  // Even if state moves back to Idle, it was once loading, so it remains
  // opaque.
  SetNetworkState(WebMediaPlayer::kNetworkStateIdle);
  EXPECT_TRUE(MediaShouldBeOpaque());
}

TEST_P(HTMLMediaElementTest, SelectNextSourceChildMediaQueryMatching) {
  auto* source1 =
      Media()->GetDocument().CreateRawElement(html_names::kSourceTag);
  source1->setAttribute(html_names::kSrcAttr,
                        AtomicString("http://example.com/not_matched.mp4"));
  source1->setAttribute(html_names::kMediaAttr, AtomicString("not all"));
  // Fill up inline attribute vector capacity to verify attribute stability.
  for (int i = 0; i < 6; ++i) {
    source1->setAttribute(AtomicString(Format("data-attr{}", i)),
                          AtomicString("val"));
  }
  Media()->AppendChild(source1);

  auto* source2 =
      Media()->GetDocument().CreateRawElement(html_names::kSourceTag);
  source2->setAttribute(html_names::kSrcAttr,
                        AtomicString("http://example.com/matched.mp4"));
  source2->setAttribute(html_names::kMediaAttr, AtomicString("all"));
  Media()->AppendChild(source2);

  String content_type;
  KURL url = SelectNextSourceChild(&content_type, HTMLMediaElement::kDoNothing);
  EXPECT_EQ(url.GetString(), "http://example.com/matched.mp4");
}

TEST_P(HTMLMediaElementTest, SourceWasAddedIgnoredWithSrcObject) {
  MediaStreamComponentVector audio_components;
  MediaStreamComponentVector video_components;
  auto* descriptor = MakeGarbageCollected<MediaStreamDescriptor>(
      audio_components, video_components);
  Media()->SetSrcObjectVariant(descriptor);
  EXPECT_TRUE(Media()->HasSrcObject());

  // With srcObject set, appending a <source> child element must be ignored.
  auto* source =
      Media()->GetDocument().CreateRawElement(html_names::kSourceTag);
  source->setAttribute(html_names::kSrcAttr,
                       AtomicString("http://example.com/test.mp4"));
  Media()->appendChild(source);

  test::RunPendingTasks();

  EXPECT_TRUE(Media()->HasSrcObject());
}

TEST_P(HTMLMediaElementTest, SourceWasAddedIgnoredWhenNetworkStateNotNoSource) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  SetReadyState(HTMLMediaElement::kHaveMetadata);
  SetNetworkState(WebMediaPlayer::kNetworkStateDecodeError);
  EXPECT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkIdle);

  auto* source =
      Media()->GetDocument().CreateRawElement(html_names::kSourceTag);
  source->setAttribute(html_names::kSrcAttr,
                       AtomicString("http://example.com/test.mp4"));
  Media()->appendChild(source);

  test::RunPendingTasks();

  EXPECT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkIdle);
}

class MockAudioSourceProviderClient final
    : public GarbageCollected<MockAudioSourceProviderClient>,
      public AudioSourceProviderClient {
 public:
  void SetFormat(uint32_t number_of_channels, float sample_rate) override {}
  void lock() override {}
  void unlock() override {}
  void OnCurrentSrcChanged(const KURL& current_src) override {}
  void Trace(Visitor* visitor) const override {
    AudioSourceProviderClient::Trace(visitor);
  }
};

TEST_P(HTMLMediaElementTest,
       AudioSourceProviderProvideInputAvoidsDynamicAllocation) {
  constexpr int kFrames = 128;
  auto provider =
      base::MakeRefCounted<WebAudioSourceProviderImpl>(nullptr, nullptr);
  WrapAudioSourceProviderForTesting(provider);
  auto* client = MakeGarbageCollected<MockAudioSourceProviderClient>();
  Media()->GetAudioSourceProvider().SetClient(client);

  scoped_refptr<AudioBus> bus = AudioBus::Create(2, kFrames);
  // Warm up `WebAudioSourceProviderImpl::bus_wrapper_` on the first call.
  Media()->GetAudioSourceProvider().ProvideInput(bus.get(), kFrames);

  for (unsigned ch = 0; ch < bus->NumberOfChannels(); ++ch) {
    std::ranges::fill(bus->Channel(ch)->MutableSpan(), 1.0f);
  }
  EXPECT_FALSE(bus->IsSilent());
  EXPECT_EQ(bus->MaxAbsValue(), 1.0f);

  auto* buffer_partition = Partitions::BufferPartition();
  buffer_partition->ResetBookkeepingForTesting();
  const size_t baseline_allocated_bytes =
      buffer_partition->total_size_of_allocated_bytes_.load(
          std::memory_order_relaxed);

  Media()->GetAudioSourceProvider().ProvideInput(bus.get(), kFrames);

  EXPECT_EQ(buffer_partition->max_size_of_allocated_bytes_.load(
                std::memory_order_relaxed),
            baseline_allocated_bytes);
  // `ProvideInput()` mutable-spans each channel (keeping `AudioChannel`'s
  // silent flag cleared, unlike the early `bus->Zero()` return) and delegates
  // to `WebAudioSourceProviderImpl::ProvideInput()` to zero the sample data.
  EXPECT_FALSE(bus->IsSilent());
  EXPECT_EQ(bus->MaxAbsValue(), 0.0f);

  Media()->GetAudioSourceProvider().SetClient(nullptr);
  WrapAudioSourceProviderForTesting(nullptr);
}

TEST_P(HTMLMediaElementTest, MutedAttributeWouldMute) {
  ScopedMediaElementMutedDefaultStateForTest scoped_feature(false);
  Document& document = Media()->GetDocument();

  Media()->SetBooleanAttribute(html_names::kMutedAttr, true);
  EXPECT_FALSE(Media()->muted());
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kHTMLMediaElementMutedAttributeWouldMute));
  PerformMicrotaskCheckpoint();
  EXPECT_TRUE(document.IsUseCounted(
      WebFeature::kHTMLMediaElementMutedAttributeWouldMute));
}

TEST_P(HTMLMediaElementTest, MutedAttributeWouldMuteNotCounted) {
  ScopedMediaElementMutedDefaultStateForTest scoped_feature(false);
  Document& document = Media()->GetDocument();

  // Not counted when set by the parser.
  document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<audio muted></audio><video muted></video>");
  PerformMicrotaskCheckpoint();
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kHTMLMediaElementMutedAttributeWouldMute));

  // Not counted when muted right after setting the attribute.
  Media()->SetBooleanAttribute(html_names::kMutedAttr, true);
  Media()->setMuted(true);
  PerformMicrotaskCheckpoint();
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kHTMLMediaElementMutedAttributeWouldMute));
}

namespace {

class ScopedPromiseHookForTest {
  STACK_ALLOCATED();

 public:
  using Callback =
      base::FunctionRef<void(v8::PromiseHookType, v8::Local<v8::Promise>)>;

  ScopedPromiseHookForTest(v8::Isolate* isolate, Callback callback)
      : isolate_(isolate), callback_(callback) {
    DCHECK(!current_callback_);
    current_callback_ = &callback_;
    isolate_->SetPromiseHook(&OnPromiseHook);
  }

  ~ScopedPromiseHookForTest() {
    isolate_->SetPromiseHook(nullptr);
    current_callback_ = nullptr;
  }

 private:
  static void OnPromiseHook(v8::PromiseHookType type,
                            v8::Local<v8::Promise> promise,
                            v8::Local<v8::Value>) {
    if (current_callback_) {
      (*current_callback_)(type, promise);
    }
  }

  v8::Isolate* isolate_;
  Callback callback_;
  static Callback* current_callback_;
};

ScopedPromiseHookForTest::Callback*
    ScopedPromiseHookForTest::current_callback_ = nullptr;

}  // namespace

TEST_P(HTMLMediaElementTest, RejectPlayPromisesSafeUnderReentrantLoad) {
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDomWindow()->GetFrame());
  ASSERT_TRUE(script_state);
  ScriptState::Scope scope(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();

  Media()->setMuted(true);
  auto play_silent = [&]() {
    ScriptPromise<IDLUndefined> promise =
        Media()->playForBindings(script_state);
    promise.MarkAsSilent();
    return promise.V8Promise();
  };

  v8::Local<v8::Promise> p0 = play_silent();
  v8::Local<v8::Promise> p1 = play_silent();
  v8::Local<v8::Promise> p2 = play_silent();
  v8::Global<v8::Promise> p3;

  bool reentered = false;
  auto hook = [&](v8::PromiseHookType type, v8::Local<v8::Promise> promise) {
    if (type == v8::PromiseHookType::kResolve && !reentered && promise == p1) {
      reentered = true;
      p3.Reset(isolate, play_silent());
      Media()->load();
    }
  };
  {
    ScopedPromiseHookForTest promise_hook(isolate, hook);
    Media()->load();
  }

  EXPECT_TRUE(reentered);
  ASSERT_FALSE(p3.IsEmpty());
  EXPECT_EQ(p0->State(), v8::Promise::kRejected);
  EXPECT_EQ(p1->State(), v8::Promise::kRejected);
  EXPECT_EQ(p2->State(), v8::Promise::kRejected);
  EXPECT_EQ(p3.Get(isolate)->State(), v8::Promise::kRejected);
}

TEST_P(HTMLMediaElementTest,
       ResolveScheduledPlayPromisesSafeUnderReentrantPlay) {
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDomWindow()->GetFrame());
  ASSERT_TRUE(script_state);
  ScriptState::Scope scope(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();

  WaitForPlayer();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();

  v8::Local<v8::Promise> p0 =
      Media()->playForBindings(script_state).V8Promise();
  v8::Local<v8::Promise> p1 =
      Media()->playForBindings(script_state).V8Promise();
  v8::Local<v8::Promise> p2 =
      Media()->playForBindings(script_state).V8Promise();
  v8::Global<v8::Promise> p3;

  bool reentered = false;
  auto hook = [&](v8::PromiseHookType type, v8::Local<v8::Promise> promise) {
    if (type == v8::PromiseHookType::kResolve && !reentered && promise == p1) {
      reentered = true;
      p3.Reset(isolate, Media()->playForBindings(script_state).V8Promise());
    }
  };
  {
    ScopedPromiseHookForTest promise_hook(isolate, hook);
    test::RunPendingTasks();
  }

  EXPECT_TRUE(reentered);
  ASSERT_FALSE(p3.IsEmpty());
  EXPECT_EQ(p0->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(p1->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(p2->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(p3.Get(isolate)->State(), v8::Promise::kFulfilled);
}

TEST_P(HTMLMediaElementTest,
       NestedLoadDuringLazyResumptionClosesActiveMediaSource) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);
  SetSecurityOrigin("http://example.com");
  Media()->GetDocument().GetSettings()->SetScriptEnabled(true);
  Media()->GetDocument().body()->appendChild(Media());

  auto attachment = base::MakeRefCounted<StubMediaSourceAttachment>();
  auto* handle = MakeGarbageCollected<StubMediaSourceHandle>(attachment);

  auto* controls = MakeGarbageCollected<ReentrantMediaControls>(*Media());
  SetMediaControlsForTesting(controls);

  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("lazy"));
  Media()->SetSrcObjectVariant(handle);
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->IsLazyLoadDeferred());
  EXPECT_EQ(attachment->start_count(), 0);

  bool reentered = false;
  controls->SetOnNetworkStateChanged(BindRepeating(
      [](HTMLMediaElement* media, bool* reentered) {
        if (*reentered ||
            media->getNetworkState() != HTMLMediaElement::kNetworkLoading) {
          return;
        }
        *reentered = true;
        media->load();
      },
      WrapWeakPersistent(Media()), Unretained(&reentered)));

  // Resume lazy loading via microtask. The re-entrant load() during
  // SetNetworkState(kNetworkLoading) schedules a follow-up load_timer_; when
  // that second LoadResource() runs against the spent single-use handle, it
  // must close the active MediaSourceAttachment before overwriting it.
  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("eager"));
  PerformMicrotaskCheckpoint();
  EXPECT_TRUE(reentered);
  EXPECT_EQ(attachment->start_count(), 1);
  EXPECT_EQ(attachment->close_count(), 0);

  test::RunPendingTasks();
  EXPECT_EQ(attachment->start_count(), 1);
  EXPECT_EQ(attachment->close_count(), 1);
  EXPECT_FALSE(Media()->HasMediaSource());
  EXPECT_FALSE(Media()->GetWebMediaPlayer());
}

TEST_P(HTMLMediaElementTest,
       ReentrantSrcObjectClearDuringSelectMediaResourceIsSafe) {
  SetSecurityOrigin("http://example.com");
  Media()->GetDocument().body()->appendChild(Media());

  auto attachment = base::MakeRefCounted<StubMediaSourceAttachment>();
  auto* handle = MakeGarbageCollected<StubMediaSourceHandle>(attachment);

  auto* controls = MakeGarbageCollected<ReentrantMediaControls>(*Media());
  SetMediaControlsForTesting(controls);

  bool reentered = false;
  controls->SetOnNetworkStateChanged(BindRepeating(
      [](HTMLMediaElement* media, bool* reentered) {
        if (*reentered ||
            media->getNetworkState() != HTMLMediaElement::kNetworkLoading) {
          return;
        }
        *reentered = true;
        media->SetSrcObjectVariant(
            static_cast<MediaStreamDescriptor*>(nullptr));
      },
      WrapWeakPersistent(Media()), Unretained(&reentered)));

  Media()->SetSrcObjectVariant(handle);
  test::RunPendingTasks();

  EXPECT_TRUE(reentered);
  EXPECT_EQ(attachment->start_count(), 0);
  EXPECT_EQ(attachment->close_count(), 0);
  EXPECT_FALSE(Media()->HasMediaSource());
  EXPECT_FALSE(Media()->GetWebMediaPlayer());
}

TEST_P(HTMLMediaElementTest,
       LoadResourceClosesActiveMediaSourceBeforeReattaching) {
  SetSecurityOrigin("http://example.com");

  auto attachment = base::MakeRefCounted<StubMediaSourceAttachment>();
  auto* handle = MakeGarbageCollected<StubMediaSourceHandle>(attachment);
  Media()->SetSrcObjectVariant(handle);
  test::RunPendingTasks();

  ASSERT_EQ(attachment->start_count(), 1);
  ASSERT_EQ(attachment->close_count(), 0);
  ASSERT_TRUE(Media()->HasMediaSource());
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  // Re-entering LoadResource() while the single-use MediaSourceHandle is
  // already spent must close the active attachment before attempting to attach
  // again (so it cannot be overwritten and orphaned without Close()).
  CallLoadResourceForTesting(
      WebMediaPlayerSource(WebURL(KURL(SrcSchemeToURL(TestURLScheme::kBlob)))),
      String());

  EXPECT_EQ(attachment->close_count(), 1);
  EXPECT_FALSE(Media()->HasMediaSource());
  EXPECT_FALSE(Media()->GetWebMediaPlayer());
}

TEST_P(HTMLMediaElementTest, CloseMediaSourceDoesNotDoubleCloseOnReentrancy) {
  SetSecurityOrigin("http://example.com");

  auto attachment = base::MakeRefCounted<StubMediaSourceAttachment>();
  attachment->SetOnClose(BindRepeating(
      [](HTMLMediaElement* media) {
        if (media) {
          media->CloseMediaSource();
        }
      },
      WrapWeakPersistent(Media())));
  auto* handle = MakeGarbageCollected<StubMediaSourceHandle>(attachment);
  Media()->SetSrcObjectVariant(handle);
  test::RunPendingTasks();

  ASSERT_TRUE(Media()->HasMediaSource());
  Media()->CloseMediaSource();

  EXPECT_EQ(attachment->close_count(), 1);
  EXPECT_FALSE(Media()->HasMediaSource());
}

TEST_P(HTMLMediaElementTest, MediaSourceOpenedWithoutAttachmentIsIgnored) {
  ASSERT_FALSE(Media()->HasMediaSource());
  CallMediaSourceOpenedForTesting(nullptr);
  EXPECT_FALSE(Media()->HasMediaSource());
}

TEST_P(HTMLMediaElementTest, LoadDeferredMediaCancelsPendingLoadTimer) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);
  SetSecurityOrigin("http://example.com");
  Media()->GetDocument().GetSettings()->SetScriptEnabled(true);
  Media()->GetDocument().body()->appendChild(Media());

  // Put the element into lazy-deferred state with NETWORK_EMPTY.
  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("lazy"));
  SetLazyMediaLoadStateToDeferredForTesting();
  ASSERT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkEmpty);

  // Switching to eager queues LoadDeferredMediaIfNeededInternal() while
  // appending <source> in the same turn arms load_timer_ via
  // InvokeResourceSelectionAlgorithm().
  Media()->setAttribute(html_names::kLoadingAttr, AtomicString("eager"));
  auto* source =
      Media()->GetDocument().CreateRawElement(html_names::kSourceTag);
  source->setAttribute(html_names::kSrcAttr,
                       SrcSchemeToURL(TestURLScheme::kHttp));
  Media()->appendChild(source);

  PerformMicrotaskCheckpoint();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());
  ASSERT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkLoading);

  // The pending load_timer_ must have been cancelled so a second selection pass
  // does not run and transition the element to NETWORK_NO_SOURCE.
  test::RunPendingTasks();
  EXPECT_TRUE(Media()->GetWebMediaPlayer());
  EXPECT_EQ(Media()->getNetworkState(), HTMLMediaElement::kNetworkLoading);
}

TEST_P(HTMLMediaElementTest, StartPlayerLoadHandlesPlayerClearedDuringLoad) {
  SetSecurityOrigin("http://example.com");
  Media()->GetDocument().body()->appendChild(Media());

  // Simulate WebMediaPlayer::Load() synchronously clearing `web_media_player_`
  // (e.g., via an immediate load failure that re-entrantly invokes load() or
  // ClearMediaPlayer()). StartPlayerLoad() must return without dereferencing
  // the cleared player.
  EXPECT_CALL(*MockMediaPlayer(), Load(_, _, _, _))
      .WillOnce([this](WebMediaPlayer::LoadType, const WebMediaPlayerSource&,
                       WebMediaPlayer::CorsMode, bool) {
        ClearMediaPlayer();
        return WebMediaPlayer::LoadTiming::kImmediate;
      });
  EXPECT_CALL(*MockMediaPlayer(), SetLatencyHint(_)).Times(0);

  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  EXPECT_FALSE(Media()->GetWebMediaPlayer());
}

TEST_P(HTMLMediaElementTest, TaintedMediaHidesErrorMessageAfterHaveMetadata) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  EXPECT_CALL(*MockMediaPlayer(), WouldTaintOrigin())
      .WillRepeatedly(Return(true));
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);
  SetReadyState(HTMLMediaElement::kHaveMetadata);
  EXPECT_FALSE(MediaShouldBeOpaque());

  MediaLoadingFailed(WebMediaPlayer::kNetworkStateDecodeError,
                     "Invalid top-level ISO BMFF box type GxKx");
  ASSERT_TRUE(Media()->error());
  EXPECT_EQ(Media()->error()->code(), MediaError::kMediaErrDecode);
  EXPECT_TRUE(Media()->error()->message().empty());

  MediaLoadingFailed(WebMediaPlayer::kNetworkStateNetworkError,
                     "Network details");
  ASSERT_TRUE(Media()->error());
  EXPECT_EQ(Media()->error()->code(), MediaError::kMediaErrNetwork);
  EXPECT_TRUE(Media()->error()->message().empty());
}

TEST_P(HTMLMediaElementTest,
       TaintedMediaHidesFormatErrorMessageAfterHaveMetadata) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  EXPECT_CALL(*MockMediaPlayer(), WouldTaintOrigin())
      .WillRepeatedly(Return(true));
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);
  SetReadyState(HTMLMediaElement::kHaveMetadata);
  EXPECT_FALSE(MediaShouldBeOpaque());

  MediaLoadingFailed(WebMediaPlayer::kNetworkStateFormatError,
                     "Format details");
  ASSERT_TRUE(Media()->error());
  EXPECT_EQ(Media()->error()->code(), MediaError::kMediaErrSrcNotSupported);
  EXPECT_TRUE(Media()->error()->message().empty());
}

TEST_P(HTMLMediaElementTest,
       UntaintedMediaPreservesErrorMessageAfterHaveMetadata) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  EXPECT_CALL(*MockMediaPlayer(), WouldTaintOrigin())
      .WillRepeatedly(Return(false));
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);
  SetReadyState(HTMLMediaElement::kHaveMetadata);
  EXPECT_FALSE(MediaShouldBeOpaque());

  MediaLoadingFailed(WebMediaPlayer::kNetworkStateDecodeError,
                     "Decode details");
  ASSERT_TRUE(Media()->error());
  EXPECT_EQ(Media()->error()->code(), MediaError::kMediaErrDecode);
  EXPECT_EQ(Media()->error()->message(), "Decode details");

  EXPECT_CALL(*MockMediaPlayer(), GetNetworkState())
      .WillRepeatedly(Return(WebMediaPlayer::kNetworkStateNetworkError));
  MediaLoadingFailed(WebMediaPlayer::kNetworkStateNetworkError,
                     "Network details");
  ASSERT_TRUE(Media()->error());
  EXPECT_EQ(Media()->error()->code(), MediaError::kMediaErrNetwork);
  EXPECT_EQ(Media()->error()->message(), "Network details");
}

TEST_P(HTMLMediaElementTest, MseMediaPreservesErrorMessageAfterHaveMetadata) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();
  ASSERT_TRUE(Media()->GetWebMediaPlayer());

  SetMediaSourceAttachment(base::MakeRefCounted<StubMediaSourceAttachment>());
  EXPECT_CALL(*MockMediaPlayer(), WouldTaintOrigin())
      .WillRepeatedly(Return(true));

  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);
  SetReadyState(HTMLMediaElement::kHaveMetadata);

  MediaLoadingFailed(WebMediaPlayer::kNetworkStateDecodeError,
                     "MSE decode details");
  ASSERT_TRUE(Media()->error());
  EXPECT_EQ(Media()->error()->code(), MediaError::kMediaErrDecode);
  EXPECT_EQ(Media()->error()->message(), "MSE decode details");
}

TEST_P(HTMLMediaElementTest, WasAlwaysMutedWithZeroVolume) {
  Media()->SetSrc(SrcSchemeToURL(TestURLScheme::kHttp));
  test::RunPendingTasks();

  Media()->setMuted(false);
  Media()->setVolume(0.0);
  EXPECT_FALSE(Media()->muted());
  EXPECT_EQ(0.0, Media()->EffectiveMediaVolume());
  EXPECT_TRUE(WasAlwaysMuted());

  Media()->Play();
  SetReadyState(HTMLMediaElement::kHaveEnoughData);
  test::RunPendingTasks();
  EXPECT_FALSE(Media()->paused());
  EXPECT_TRUE(WasAlwaysMuted());

  Media()->setVolume(0.5);
  EXPECT_FALSE(WasAlwaysMuted());
}

TEST_P(HTMLMediaElementTest,
       AudioSourceUseCounterRecordedWhenCdmAttachedBeforeSourceNode) {
  Document& document = Media()->GetDocument();
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));

  NotifyCdmAttached({});
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));

  auto* client = MakeGarbageCollected<MockAudioSourceProviderClient>();
  Media()->SetAudioSourceNode(client);
  EXPECT_TRUE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));

  Media()->SetAudioSourceNode(nullptr);
}

TEST_P(HTMLMediaElementTest,
       AudioSourceUseCounterRecordedWhenSourceNodeAttachedBeforeCdm) {
  Document& document = Media()->GetDocument();
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));

  auto* client = MakeGarbageCollected<MockAudioSourceProviderClient>();
  Media()->SetAudioSourceNode(client);
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));

  NotifyCdmAttached({});
  EXPECT_TRUE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));

  Media()->SetAudioSourceNode(nullptr);
}

TEST_P(HTMLMediaElementTest,
       AudioSourceUseCounterNotRecordedAfterPlayerCleared) {
  Document& document = Media()->GetDocument();

  NotifyCdmAttached({});
  ClearMediaPlayer();

  auto* client = MakeGarbageCollected<MockAudioSourceProviderClient>();
  Media()->SetAudioSourceNode(client);
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));

  Media()->SetAudioSourceNode(nullptr);
}

TEST_P(HTMLMediaElementTest,
       AudioSourceRestrictionMessageWhenCdmAttachedBeforeSourceNode) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kEncryptedMediaWebAudioRestriction);
  ConsoleMessageStorage& storage =
      Media()->GetDocument().GetPage()->GetConsoleMessageStorage();
  const wtf_size_t initial_size = storage.size();

  NotifyCdmAttached({});
  EXPECT_EQ(storage.size(), initial_size);

  auto* client = MakeGarbageCollected<MockAudioSourceProviderClient>();
  Media()->SetAudioSourceNode(client);
  ASSERT_EQ(storage.size(), initial_size + 1);
  const ConsoleMessage* message = storage.at(storage.size() - 1);
  EXPECT_EQ(message->GetSource(),
            mojom::blink::ConsoleMessageSource::kSecurity);
  EXPECT_EQ(message->GetLevel(), mojom::blink::ConsoleMessageLevel::kInfo);
  EXPECT_TRUE(message->Message().contains("encrypted media restrictions"));

  Media()->SetAudioSourceNode(nullptr);
}

TEST_P(HTMLMediaElementTest,
       AudioSourceRestrictionMessageWhenSourceNodeAttachedBeforeCdm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kEncryptedMediaWebAudioRestriction);
  ConsoleMessageStorage& storage =
      Media()->GetDocument().GetPage()->GetConsoleMessageStorage();
  const wtf_size_t initial_size = storage.size();

  auto* client = MakeGarbageCollected<MockAudioSourceProviderClient>();
  Media()->SetAudioSourceNode(client);
  EXPECT_EQ(storage.size(), initial_size);

  NotifyCdmAttached({});
  ASSERT_EQ(storage.size(), initial_size + 1);
  const ConsoleMessage* message = storage.at(storage.size() - 1);
  EXPECT_EQ(message->GetSource(),
            mojom::blink::ConsoleMessageSource::kSecurity);
  EXPECT_EQ(message->GetLevel(), mojom::blink::ConsoleMessageLevel::kInfo);
  EXPECT_TRUE(message->Message().contains("encrypted media restrictions"));

  Media()->SetAudioSourceNode(nullptr);
}

TEST_P(HTMLMediaElementTest,
       AudioSourceNoRestrictionMessageWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(media::kEncryptedMediaWebAudioRestriction);
  Document& document = Media()->GetDocument();
  ConsoleMessageStorage& storage =
      document.GetPage()->GetConsoleMessageStorage();
  const wtf_size_t initial_size = storage.size();

  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));
  auto* client = MakeGarbageCollected<MockAudioSourceProviderClient>();
  Media()->SetAudioSourceNode(client);
  NotifyCdmAttached({});

  EXPECT_TRUE(document.IsUseCounted(
      WebFeature::kMediaElementAudioSourceWithEncryptedMedia));
  EXPECT_EQ(storage.size(), initial_size);

  Media()->SetAudioSourceNode(nullptr);
}

}  // namespace blink
