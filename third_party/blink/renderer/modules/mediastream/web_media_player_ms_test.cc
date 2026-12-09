// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/web/modules/mediastream/web_media_player_ms.h"

#include <stddef.h>

#include <memory>
#include <utility>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "cc/layers/layer.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "media/base/media_content_type.h"
#include "media/base/media_util.h"
#include "media/base/test_helpers.h"
#include "media/base/video_frame.h"
#include "media/gfx/mock_mappable_shared_image_video_frame_pool.h"
#include "media/video/mock_gpu_video_accelerator_factories.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_fullscreen_video_status.h"
#include "third_party/blink/public/platform/web_media_player.h"
#include "third_party/blink/public/platform/web_media_player_source.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_audio_renderer.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_renderer_factory.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_video_track.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_video_source.h"
#include "third_party/blink/renderer/modules/mediastream/web_media_player_ms_compositor.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/media/media_player_client.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component_impl.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/io_task_runner_testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

using ::testing::_;
using ::testing::ByRef;
using ::testing::Eq;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using ::testing::StrictMock;
using ::testing::WithArgs;

namespace blink {

enum class FrameType {
  NORMAL_FRAME = 0,
  BROKEN_FRAME = -1,
  TEST_BRAKE = -2,  // Signal to pause message loop.
  MIN_TYPE = TEST_BRAKE
};

class MockSurfaceLayerBridge : public WebSurfaceLayerBridge {
 public:
  MockSurfaceLayerBridge() {
    ON_CALL(*this, GetSurfaceId).WillByDefault(ReturnRef(surface_id_));
  }

  MOCK_CONST_METHOD0(GetCcLayer, cc::Layer*());
  MOCK_CONST_METHOD0(GetFrameSinkId, const viz::FrameSinkId&());
  MOCK_CONST_METHOD0(GetSurfaceId, const viz::SurfaceId&());
  MOCK_METHOD1(SetContentsOpaque, void(bool));
  MOCK_METHOD0(CreateSurfaceLayer, void());
  MOCK_METHOD0(ClearSurfaceId, void());
  MOCK_METHOD0(ClearObserver, void());
  MOCK_METHOD0(RegisterFrameSinkHierarchy, void());
  MOCK_METHOD0(UnregisterFrameSinkHierarchy, void());
  MOCK_METHOD1(ReparentFrameSinkHierarchy, void(const viz::FrameSinkId&));

  viz::FrameSinkId frame_sink_id_ = viz::FrameSinkId(1, 1);
  viz::LocalSurfaceId local_surface_id_ = viz::LocalSurfaceId(
      11,
      base::UnguessableToken::CreateForTesting(0x111111, 0));
  viz::SurfaceId surface_id_ =
      viz::SurfaceId(frame_sink_id_, local_surface_id_);
};

using TestFrame = std::pair<FrameType, scoped_refptr<media::VideoFrame>>;

static const int kOddSizeOffset = 3;
static const int kStandardWidth = 320;
static const int kStandardHeight = 240;

class FakeWebMediaPlayerDelegate : public WebMediaPlayerDelegate {
 public:
  FakeWebMediaPlayerDelegate() {}

  FakeWebMediaPlayerDelegate(const FakeWebMediaPlayerDelegate&) = delete;
  FakeWebMediaPlayerDelegate& operator=(const FakeWebMediaPlayerDelegate&) =
      delete;

  ~FakeWebMediaPlayerDelegate() override {
    DCHECK(!observer_);
    DCHECK(is_gone_);
  }

  int AddObserver(Observer* observer) override {
    observer_ = observer;
    return delegate_id_;
  }

  void RemoveObserver(int delegate_id) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    observer_ = nullptr;
  }

  void DidMediaMetadataChange(int delegate_id,
                              bool has_audio,
                              bool has_video,
                              media::MediaContentType type) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    has_audio_ = has_audio;
    ++metadata_change_count_;
  }

  bool has_audio() const { return has_audio_; }
  int metadata_change_count() const { return metadata_change_count_; }

  void DidPlay(int delegate_id) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    is_gone_ = false;
  }

  void DidPause(int delegate_id, bool reached_end_of_stream) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    EXPECT_FALSE(reached_end_of_stream);
    EXPECT_FALSE(is_gone_);
  }

  void PlayerGone(int delegate_id) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    is_gone_ = true;
  }

  void SetIdle(int delegate_id, bool is_idle) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    is_idle_ = is_idle;
  }

  bool IsIdle(int delegate_id) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    return is_idle_;
  }

  void ClearStaleFlag(int delegate_id) override {
    EXPECT_EQ(delegate_id_, delegate_id);
  }

  bool IsStale(int delegate_id) override {
    EXPECT_EQ(delegate_id_, delegate_id);
    return false;
  }

  bool IsPageHidden() override { return is_page_hidden_; }

  void set_page_hidden(bool is_page_hidden) {
    is_page_hidden_ = is_page_hidden;
  }

  int delegate_id() { return delegate_id_; }

 private:
  int delegate_id_ = 1234;
  raw_ptr<Observer> observer_ = nullptr;
  bool is_page_hidden_ = false;
  bool is_gone_ = true;
  bool is_idle_ = false;
  bool has_audio_ = false;
  int metadata_change_count_ = 0;
};

class ReusableMessageLoopEvent {
 public:
  ReusableMessageLoopEvent() : event_(new media::WaitableMessageLoopEvent()) {}

  base::OnceClosure GetClosure() const { return event_->GetClosure(); }

  media::PipelineStatusCallback GetPipelineStatusCB() const {
    return event_->GetPipelineStatusCB();
  }

  void RunAndWait() {
    event_->RunAndWait();
    event_ = std::make_unique<media::WaitableMessageLoopEvent>();
  }

  void RunAndWaitForStatus(media::PipelineStatus expected) {
    event_->RunAndWaitForStatus(expected);
    event_ = std::make_unique<media::WaitableMessageLoopEvent>();
  }

 private:
  std::unique_ptr<media::WaitableMessageLoopEvent> event_;
};

// The class is used mainly to inject VideoFrames into WebMediaPlayerMS.
class MockMediaStreamVideoRenderer : public MediaStreamVideoRenderer {
 public:
  MockMediaStreamVideoRenderer(
      const scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      ReusableMessageLoopEvent* message_loop_controller,
      const MediaStreamVideoRenderer::RepaintCB& repaint_cb,
      raw_ptr<base::test::TaskEnvironment> task_environment)
      : started_(false),
        standard_size_(kStandardWidth, kStandardHeight),
        task_runner_(task_runner),
        message_loop_controller_(message_loop_controller),
        repaint_cb_(repaint_cb),
        delay_till_next_generated_frame_(base::Seconds(1.0 / 30.0)),
        task_environment_(task_environment) {}

  // Implementation of MediaStreamVideoRenderer
  void Start() override;
  void Stop() override;
  void Resume() override;
  void Pause() override;

  // Methods for test use
  void QueueFrames(const Vector<int>& timestamps_or_frame_type,
                   bool opaque_frame = true,
                   bool odd_size_frame = false,
                   int double_size_index = -1,
                   media::VideoRotation rotation = media::VIDEO_ROTATION_0);
  bool Started() { return started_; }
  bool Paused() { return paused_; }

  void set_standard_size(const gfx::Size& size) { standard_size_ = size; }
  const gfx::Size& get_standard_size() { return standard_size_; }

  // Main function that pushes a frame into WebMediaPlayerMS
  void InjectFrame();

 private:
  ~MockMediaStreamVideoRenderer() override = default;

  // Methods for test use
  void AddFrame(FrameType category, scoped_refptr<media::VideoFrame> frame);

  bool started_;
  bool paused_;
  gfx::Size standard_size_;

  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
  const raw_ptr<ReusableMessageLoopEvent, DanglingUntriaged>
      message_loop_controller_;
  const MediaStreamVideoRenderer::RepaintCB repaint_cb_;

  base::circular_deque<TestFrame> frames_;
  base::TimeDelta delay_till_next_generated_frame_;
  // Used for computing the display time for frames.
  raw_ptr<base::test::TaskEnvironment> task_environment_;
};

class MockMediaStreamAudioRenderer : public MediaStreamAudioRenderer {
 public:
  MockMediaStreamAudioRenderer() {}

  void Start() override { started_ = true; }
  void Stop() override {
    started_ = false;
    playing_ = false;
  }
  void Play() override { playing_ = true; }
  void Pause() override { playing_ = false; }
  MOCK_METHOD(void, SetVolume, (float volume));

  void SwitchOutputDevice(const std::string& device_id,
                          media::OutputDeviceStatusCB callback) override {}
  base::TimeDelta GetCurrentRenderTime() override { return base::TimeDelta(); }

  bool Started() const { return started_; }
  bool Playing() const { return playing_; }

 protected:
  ~MockMediaStreamAudioRenderer() override {}

 private:
  bool started_ = false;
  bool playing_ = false;
};

void MockMediaStreamVideoRenderer::Start() {
  started_ = true;
  paused_ = false;
  PostCrossThreadTask(
      *task_runner_, FROM_HERE,
      CrossThreadBindOnce(&MockMediaStreamVideoRenderer::InjectFrame,
                          WrapRefCounted(this)));
}

void MockMediaStreamVideoRenderer::Stop() {
  started_ = false;
  frames_.clear();
}

void MockMediaStreamVideoRenderer::Resume() {
  CHECK(started_);
  paused_ = false;
}

void MockMediaStreamVideoRenderer::Pause() {
  CHECK(started_);
  paused_ = true;
}

void MockMediaStreamVideoRenderer::AddFrame(
    FrameType category,
    scoped_refptr<media::VideoFrame> frame) {
  frames_.push_back(std::make_pair(category, std::move(frame)));
}

void MockMediaStreamVideoRenderer::QueueFrames(
    const Vector<int>& timestamp_or_frame_type,
    bool opaque_frame,
    bool odd_size_frame,
    int double_size_index,
    media::VideoRotation rotation) {
  gfx::Size standard_size = standard_size_;
  // Advance the tick clock by 100 milliseconds at the start of QueueFrames.
  task_environment_->AdvanceClock(base::Milliseconds(100));
  for (wtf_size_t i = 0; i < timestamp_or_frame_type.size(); i++) {
    // Advance the tick clock by 10 milliseconds for each frame.
    task_environment_->AdvanceClock(base::Milliseconds(10));
    const int token = timestamp_or_frame_type[i];
    if (static_cast<int>(i) == double_size_index) {
      standard_size =
          gfx::Size(standard_size_.width() * 2, standard_size_.height() * 2);
    }
    if (token < static_cast<int>(FrameType::MIN_TYPE)) {
      NOTREACHED() << "Unrecognized frame type: " << token;
    }

    if (token < 0) {
      AddFrame(static_cast<FrameType>(token), nullptr);
      continue;
    }

    if (token >= 0) {
      gfx::Size frame_size;
      if (odd_size_frame) {
        frame_size.SetSize(standard_size.width() - kOddSizeOffset,
                           standard_size.height() - kOddSizeOffset);
      } else {
        frame_size.SetSize(standard_size.width(), standard_size.height());
      }

      auto frame = media::VideoFrame::CreateZeroInitializedFrame(
          opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
          frame_size, gfx::Rect(frame_size), frame_size,
          base::Milliseconds(token));

      // MediaStreamRemoteVideoSource does not explicitly set the rotation
      // for unrotated frames, so that is not done here either.
      if (rotation != media::VIDEO_ROTATION_0)
        frame->metadata().transformation = rotation;

      frame->metadata().reference_time =
          base::TimeTicks::Now() + base::Milliseconds(token);

      AddFrame(FrameType::NORMAL_FRAME, frame);
      continue;
    }
  }
}

void MockMediaStreamVideoRenderer::InjectFrame() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  if (!started_)
    return;

  if (frames_.empty()) {
    message_loop_controller_->GetClosure().Run();
    return;
  }

  auto frame = frames_.front();
  frames_.pop_front();

  if (frame.first == FrameType::BROKEN_FRAME)
    return;

  // For pause case, the provider will still let the stream continue, but
  // not send the frames to the player. As is the same case in reality.
  if (frame.first == FrameType::NORMAL_FRAME) {
    if (!paused_)
      repaint_cb_.Run(frame.second);

    for (size_t i = 0; i < frames_.size(); ++i) {
      if (frames_[i].first == FrameType::NORMAL_FRAME) {
        delay_till_next_generated_frame_ =
            (frames_[i].second->timestamp() - frame.second->timestamp()) /
            (i + 1);
        break;
      }
    }
  }

  PostDelayedCrossThreadTask(
      *task_runner_, FROM_HERE,
      CrossThreadBindOnce(&MockMediaStreamVideoRenderer::InjectFrame,
                          WrapRefCounted(this)),
      delay_till_next_generated_frame_);

  // This will pause the |message_loop_|, and the purpose is to allow the main
  // test function to do some operations (e.g. call pause(), switch to
  // background rendering, etc) on WebMediaPlayerMS before resuming
  // |message_loop_|.
  if (frame.first == FrameType::TEST_BRAKE)
    message_loop_controller_->GetClosure().Run();
}

class MockWebVideoFrameSubmitter : public WebVideoFrameSubmitter {
 public:
  // WebVideoFrameSubmitter implementation.
  MOCK_METHOD0(StopUsingProvider, void());
  MOCK_METHOD0(DidReceiveFrame, void());
  MOCK_METHOD1(EnableSubmission, void(viz::SurfaceId));
  MOCK_METHOD0(StartRendering, void());
  MOCK_METHOD0(StopRendering, void());
  MOCK_METHOD1(MockInitialize, void(cc::VideoFrameProvider*));
  MOCK_METHOD1(SetTransform, void(media::VideoTransformation));
  MOCK_METHOD1(SetIsSurfaceVisible, void(bool));
  MOCK_METHOD1(SetIsPageVisible, void(bool));
  MOCK_METHOD1(SetForceSubmit, void(bool));
  MOCK_METHOD1(SetForceBeginFrames, void(bool));
  MOCK_CONST_METHOD0(IsDrivingFrameUpdates, bool());
  MOCK_CONST_METHOD0(GetExpectedDisplayTime, std::optional<base::TimeTicks>());

  void Initialize(cc::VideoFrameProvider* provider,
                  bool is_media_stream) override {
    provider_ = provider;
    MockInitialize(provider);
  }

 private:
  raw_ptr<cc::VideoFrameProvider> provider_;
};

// The class is used to generate a MockVideoProvider in
// WebMediaPlayerMS::load().
class MockRenderFactory : public MediaStreamRendererFactory {
 public:
  MockRenderFactory(
      const scoped_refptr<base::SingleThreadTaskRunner>& task_runner,
      ReusableMessageLoopEvent* message_loop_controller,
      raw_ptr<base::test::TaskEnvironment> task_environment)
      : task_runner_(task_runner),
        message_loop_controller_(message_loop_controller),
        task_environment_(task_environment) {}

  scoped_refptr<MediaStreamVideoRenderer> GetVideoRenderer(
      const WebMediaStream& web_stream,
      const MediaStreamVideoRenderer::RepaintCB& repaint_cb,
      scoped_refptr<base::SequencedTaskRunner> video_task_runner,
      scoped_refptr<base::SingleThreadTaskRunner> main_render_task_runner)
      override;

  MockMediaStreamVideoRenderer* provider() {
    return static_cast<MockMediaStreamVideoRenderer*>(provider_.get());
  }

  scoped_refptr<MediaStreamAudioRenderer> GetAudioRenderer(
      const WebMediaStream& web_stream,
      WebLocalFrame* web_frame,
      const WebString& device_id,
      base::RepeatingCallback<void()> on_render_error_callback) override {
    if (!web_stream.IsNull() && static_cast<MediaStreamDescriptor*>(web_stream)
                                    ->AudioComponents()
                                    .empty()) {
      return nullptr;
    }
    return audio_renderer_;
  }

  void set_audio_renderer(scoped_refptr<MediaStreamAudioRenderer> renderer) {
    audio_renderer_ = std::move(renderer);
  }

  void set_support_video_renderer(bool support) {
    DCHECK(!provider_);
    support_video_renderer_ = support;
  }

  bool support_video_renderer() const { return support_video_renderer_; }

  int video_renderer_creation_count() const {
    return video_renderer_creation_count_;
  }

 private:
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
  scoped_refptr<MediaStreamVideoRenderer> provider_;
  const raw_ptr<ReusableMessageLoopEvent> message_loop_controller_;
  bool support_video_renderer_ = true;
  int video_renderer_creation_count_ = 0;
  scoped_refptr<MediaStreamAudioRenderer> audio_renderer_;
  raw_ptr<base::test::TaskEnvironment> task_environment_;
};

scoped_refptr<MediaStreamVideoRenderer> MockRenderFactory::GetVideoRenderer(
    const WebMediaStream& web_stream,
    const MediaStreamVideoRenderer::RepaintCB& repaint_cb,
    scoped_refptr<base::SequencedTaskRunner> video_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> main_render_task_runner) {
  if (!support_video_renderer_ ||
      (!web_stream.IsNull() && static_cast<MediaStreamDescriptor*>(web_stream)
                                   ->VideoComponents()
                                   .empty())) {
    return nullptr;
  }

  ++video_renderer_creation_count_;
  provider_ = base::MakeRefCounted<MockMediaStreamVideoRenderer>(
      task_runner_, message_loop_controller_, repaint_cb, task_environment_);

  return provider_;
}

// This is the main class coordinating the tests.
// Basic workflow:
// 1. WebMediaPlayerMS::Load will generate and start
// MediaStreamVideoRenderer.
// 2. MediaStreamVideoRenderer will start pushing frames into
//    WebMediaPlayerMS repeatedly.
// 3. On WebMediaPlayerMS receiving the first frame, a cc::Layer will be
//    created.
// 4. The cc::Layer will call
//    WebMediaPlayerMSCompositor::SetVideoFrameProviderClient, which in turn
//    will trigger cc::VideoFrameProviderClient::StartRendering.
// 5. Then cc::VideoFrameProviderClient will start calling
//    WebMediaPlayerMSCompositor::UpdateCurrentFrame, GetCurrentFrame for
//    rendering repeatedly.
// 6. When WebMediaPlayerMS::pause gets called, it should trigger
//    MediaStreamVideoRenderer::Pause, and then the provider will stop
//    pushing frames into WebMediaPlayerMS, but instead digesting them;
//    simultanously, it should call cc::VideoFrameProviderClient::StopRendering,
//    so cc::VideoFrameProviderClient will stop asking frames from
//    WebMediaPlayerMSCompositor.
// 7. When WebMediaPlayerMS::play gets called, evething paused in step 6 should
//    be resumed.
class WebMediaPlayerMSTest;

class TestMediaPlayerClient final
    : public GarbageCollected<TestMediaPlayerClient>,
      public MediaPlayerClient {
 public:
  explicit TestMediaPlayerClient(WebMediaPlayerMSTest* test) : test_(test) {}

  void Trace(Visitor* visitor) const override {
    MediaPlayerClient::Trace(visitor);
  }

  void NetworkStateChanged() override;
  void ReadyStateChanged() override;
  void TimeChanged() override {}
  void Repaint() override {}
  void DurationChanged() override {}
  void SizeChanged() override;
  void SetCcLayer(cc::Layer* layer) override;
  void OnFirstFrame(base::TimeTicks, size_t) override {}

  void RemoveTrack(const media::MediaTrack&) override {}
  void AddTrack(const media::MediaTrack&) override {}
  void SetTrackState(const media::MediaTrack&,
                     media::MediaTrack::State) override {}

  void MediaSourceOpened(std::unique_ptr<WebMediaSource>) override {}
  void RemotePlaybackCompatibilityChanged(const KURL& url,
                                          bool is_compatible) override {}
  bool WasAlwaysMuted() override { return was_always_muted_; }
  void set_was_always_muted(bool was_always_muted) {
    was_always_muted_ = was_always_muted;
  }
  bool HasSelectedVideoTrack() override { return false; }
  WebMediaPlayer::TrackId GetSelectedVideoTrackId() override {
    return WebMediaPlayer::TrackId();
  }
  bool HasNativeControls() override { return false; }
  bool IsAudioElement() override;
  bool IsInAutoPIP() const override { return false; }
  void MediaRemotingStarted(
      const WebString& remote_device_friendly_name) override {}
  void MediaRemotingStopped(int error_code) override {}
  void ResumePlayback() override {}
  void PausePlayback(WebMediaPlayer::PauseReason) override {}
  void DidPlayerStartPlaying() override {}
  void DidPlayerPaused(bool) override {}
  void DidPlayerMutedStatusChange(bool muted) override {}
  void DidMediaMetadataChange(bool has_audio,
                              bool has_video,
                              media::AudioCodec audio_codec,
                              media::VideoCodec video_codec,
                              media::MediaContentType media_content_type,
                              bool is_encrypted_media) override {
    has_audio_ = has_audio;
  }
  bool has_audio() const { return has_audio_; }
  void DidPlayerMediaPositionStateChange(double playback_rate,
                                         base::TimeDelta duration,
                                         base::TimeDelta position,
                                         bool end_of_media) override {}
  void DidDisableAudioOutputSinkChanges() override {}
  void DidUseAudioServiceChange(bool uses_audio_service) override {}
  void DidPlayerSizeChange(const gfx::Size& size) override {}
  void OnRemotePlaybackDisabled(bool disabled) override {}

  int GetElementId() override;
  WebMediaPlayer::DisplayType GetDisplayType() const override;
  bool CouldPlayIfEnoughData() const override;
  void OnRequestVideoFrameCallback() override;
  void OnPictureInPictureStateChange() override {}
  void Detach() { test_ = nullptr; }

 private:
  raw_ptr<WebMediaPlayerMSTest> test_;
  bool was_always_muted_ = false;
  bool has_audio_ = false;
};

class WebMediaPlayerMSTest
    : public testing::TestWithParam<
          testing::tuple<bool /* opaque_frame */, bool /* odd_size_frame */>>,
      public cc::VideoFrameProvider::Client {
 public:
  friend class TestMediaPlayerClient;

  WebMediaPlayerMSTest()
      : render_factory_(new MockRenderFactory(
            scheduler::GetSingleThreadTaskRunnerForTesting(),
            &message_loop_controller_,
            &task_environment_)),
        gpu_factories_(new media::MockGpuVideoAcceleratorFactories(nullptr)),
        client_(MakeGarbageCollected<TestMediaPlayerClient>(this)),
        surface_layer_bridge_(
            std::make_unique<NiceMock<MockSurfaceLayerBridge>>()),
        submitter_(std::make_unique<NiceMock<MockWebVideoFrameSubmitter>>()),
        test_sii_(base::MakeRefCounted<gpu::TestSharedImageInterface>()),
        layer_set_(false),
        rendering_(false),
        background_rendering_(false) {
    surface_layer_bridge_ptr_ = surface_layer_bridge_.get();
    submitter_ptr_ = submitter_.get();
  }
  ~WebMediaPlayerMSTest() override {
    if (player_) {
      player_->Shutdown();
      player_.reset();
    }
    client_->Detach();
    base::RunLoop().RunUntilIdle();
  }

  void InitializeWebMediaPlayerMS(WebLocalFrame* frame = nullptr);

  MockMediaStreamVideoRenderer* LoadAndGetFrameProvider(bool algorithm_enabled);

  void NetworkStateChanged();
  void ReadyStateChanged();
  void SizeChanged();
  void SetCcLayer(cc::Layer* layer);

  // Implementation of cc::VideoFrameProvider::Client
  void StopUsingProvider() override;
  void StartRendering() override;
  void StopRendering() override;
  void DidReceiveFrame() override;
  bool IsDrivingFrameUpdates() const override { return true; }

  bool is_audio_element() const { return is_audio_element_; }

  // For test use
  void SetBackgroundRendering(bool background_rendering) {
    background_rendering_ = background_rendering;
  }

  void SetMappableSharedImagePoolForTesting() {
#if BUILDFLAG(IS_WIN)
    render_factory_->provider()->set_standard_size(
        WebMediaPlayerMS::kUseMappableSIVideoFramesMinResolution);
#endif  // BUILDFLAG(IS_WIN)

    player_->SetMappableSharedImagePoolForTesting(
        new media::MockMappableSharedImageVideoFramePool(&frame_ready_cbs_));
  }

  // Sets the value of the rendering_ flag. Called from expectations in the
  // test.
  void SetRendering(bool rendering) { rendering_ = rendering; }

 protected:
  MOCK_METHOD0(DoStartRendering, void());
  MOCK_METHOD0(DoStopRendering, void());
  MOCK_METHOD0(DoDidReceiveFrame, void());
  MOCK_METHOD0(DoOnPictureInPictureStateChange, void());

  MOCK_METHOD1(DoSetCcLayer, void(bool));
  MOCK_METHOD1(DoNetworkStateChanged, void(WebMediaPlayer::NetworkState));
  MOCK_METHOD1(DoReadyStateChanged, void(WebMediaPlayer::ReadyState));
  MOCK_METHOD1(CheckSizeChanged, void(gfx::Size));
  MOCK_CONST_METHOD0(GetDisplayType, WebMediaPlayer::DisplayType());
  MOCK_CONST_METHOD0(CouldPlayIfEnoughData, bool());
  MOCK_METHOD0(OnRequestVideoFrameCallback, void());
  MOCK_METHOD0(GetElementId, int());

  std::unique_ptr<WebSurfaceLayerBridge> CreateMockSurfaceLayerBridge(
      WebSurfaceLayerBridgeObserver*,
      cc::UpdateSubmissionStateCB) {
    return std::move(surface_layer_bridge_);
  }

  // Testing harness for the GetVideoFramePresentationMetadata test.
  void TestGetVideoFramePresentationMetadata(bool algorithm_enabled);

  // Testing harness for the RequestVideoFrameCallback test.
  void TestRequestFrameCallbackWithVideoFrameMetadata(bool algorithm_enabled);

  void MapTimestampsToRenderTimeTicks(
      const std::vector<base::TimeDelta>& timestamps,
      std::vector<base::TimeTicks>* wall_clock_times);

  void RunCompositorTaskRunner();

  void EnqueueMappableGpuFrame() {
    InitializeWebMediaPlayerMS();
    LoadAndGetFrameProvider(false);

    const gfx::Size frame_size(320, 240);
    auto shared_image = test_sii_->CreateSharedImage(
        {viz::MultiPlaneFormat::kNV12, frame_size, gfx::ColorSpace(),
         gpu::SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
                                  gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
                                  gpu::SHARED_IMAGE_USAGE_RASTER_READ),
         "WebMediaPlayerMSTest"},
        gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ);
    auto gpu_frame = media::VideoFrame::WrapMappableSharedImage(
        std::move(shared_image), test_sii_->GenVerifiedSyncToken(),
        base::NullCallback(), gfx::Rect(frame_size), frame_size,
        base::TimeDelta());

    compositor_->SetVideoFrameProviderClient(submitter_ptr_);
    compositor_->EnqueueFrame(std::move(gpu_frame), /*is_copy=*/false);
    RunCompositorTaskRunner();
  }

  void ShutdownPlayerAndWaitForCompositorDestruction(
      bool& compositor_destroyed) {
    base::RunLoop destroy_loop;
    EXPECT_CALL(*submitter_ptr_, StopUsingProvider()).WillOnce([&]() {
      compositor_destroyed = true;
      destroy_loop.Quit();
    });
    compositor_ = nullptr;
    player_->Shutdown();
    player_.reset();
    destroy_loop.Run();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  raw_ptr<MockRenderFactory, DanglingUntriaged> render_factory_;
  std::unique_ptr<media::MockGpuVideoAcceleratorFactories> gpu_factories_;
  FakeWebMediaPlayerDelegate delegate_;
  Persistent<TestMediaPlayerClient> client_;
  std::unique_ptr<WebMediaPlayerMS> player_;
  raw_ptr<WebMediaPlayerMSCompositor, DanglingUntriaged> compositor_;
  ReusableMessageLoopEvent message_loop_controller_;
  raw_ptr<cc::Layer> layer_;
  bool is_audio_element_ = false;
  std::vector<base::OnceClosure> frame_ready_cbs_;
  std::unique_ptr<NiceMock<MockSurfaceLayerBridge>> surface_layer_bridge_;
  std::unique_ptr<NiceMock<MockWebVideoFrameSubmitter>> submitter_;
  raw_ptr<NiceMock<MockSurfaceLayerBridge>, DanglingUntriaged>
      surface_layer_bridge_ptr_ = nullptr;
  raw_ptr<NiceMock<MockWebVideoFrameSubmitter>, DanglingUntriaged>
      submitter_ptr_ = nullptr;
  scoped_refptr<gpu::TestSharedImageInterface> test_sii_;
  base::TimeTicks deadline_min_;
  base::TimeTicks deadline_max_;

 private:
  // Main function trying to ask WebMediaPlayerMS to submit a frame for
  // rendering.
  void RenderFrame();

  bool layer_set_;
  bool rendering_;
  bool background_rendering_;

  base::WeakPtrFactory<WebMediaPlayerMSTest> weak_factory_{this};
};

void TestMediaPlayerClient::NetworkStateChanged() {
  if (test_) {
    test_->NetworkStateChanged();
  }
}
void TestMediaPlayerClient::ReadyStateChanged() {
  if (test_) {
    test_->ReadyStateChanged();
  }
}
void TestMediaPlayerClient::SizeChanged() {
  if (test_) {
    test_->SizeChanged();
  }
}
void TestMediaPlayerClient::SetCcLayer(cc::Layer* layer) {
  if (test_) {
    test_->SetCcLayer(layer);
  }
}
bool TestMediaPlayerClient::IsAudioElement() {
  return test_ ? test_->is_audio_element() : false;
}
int TestMediaPlayerClient::GetElementId() {
  return test_ ? test_->GetElementId() : 0;
}
WebMediaPlayer::DisplayType TestMediaPlayerClient::GetDisplayType() const {
  return test_ ? test_->GetDisplayType() : WebMediaPlayer::DisplayType::kInline;
}
bool TestMediaPlayerClient::CouldPlayIfEnoughData() const {
  return test_ ? test_->CouldPlayIfEnoughData() : false;
}
void TestMediaPlayerClient::OnRequestVideoFrameCallback() {
  if (test_) {
    test_->OnRequestVideoFrameCallback();
  }
}

void WebMediaPlayerMSTest::InitializeWebMediaPlayerMS(WebLocalFrame* frame) {
  CHECK(!player_);
  player_ = std::make_unique<WebMediaPlayerMS>(
      frame, client_.Get(), &delegate_, std::make_unique<media::NullMediaLog>(),
      scheduler::GetSingleThreadTaskRunnerForTesting(),
      scheduler::GetSingleThreadTaskRunnerForTesting(),
      scheduler::GetSingleThreadTaskRunnerForTesting(),
      scheduler::GetSingleThreadTaskRunnerForTesting(),
      scheduler::GetSingleThreadTaskRunnerForTesting(), gpu_factories_.get(),
      WebString(),
      blink::BindOnce(&WebMediaPlayerMSTest::CreateMockSurfaceLayerBridge,
                      Unretained(this)),
      std::move(submitter_));
  player_->SetMediaStreamRendererFactoryForTesting(
      std::unique_ptr<MediaStreamRendererFactory>(render_factory_));
}

MockMediaStreamVideoRenderer* WebMediaPlayerMSTest::LoadAndGetFrameProvider(
    bool algorithm_enabled) {
  EXPECT_FALSE(!!render_factory_->provider()) << "There should not be a "
                                                 "FrameProvider yet.";

  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveNothing));
  player_->Load(WebMediaPlayer::kLoadTypeURL, WebMediaPlayerSource(),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);
  compositor_ = player_->compositor_.get();
  EXPECT_TRUE(!!compositor_);
  compositor_->SetAlgorithmEnabledForTesting(algorithm_enabled);

  MockMediaStreamVideoRenderer* provider = nullptr;
  if (render_factory_->support_video_renderer()) {
    provider = render_factory_->provider();
    EXPECT_TRUE(!!provider);
    EXPECT_TRUE(provider->Started());
  }

  testing::Mock::VerifyAndClearExpectations(this);
  return provider;
}

void WebMediaPlayerMSTest::NetworkStateChanged() {
  WebMediaPlayer::NetworkState state = player_->GetNetworkState();
  DoNetworkStateChanged(state);
  if (state == WebMediaPlayer::NetworkState::kNetworkStateFormatError ||
      state == WebMediaPlayer::NetworkState::kNetworkStateDecodeError ||
      state == WebMediaPlayer::NetworkState::kNetworkStateNetworkError) {
    message_loop_controller_.GetPipelineStatusCB().Run(
        media::PIPELINE_ERROR_NETWORK);
  }
}

void WebMediaPlayerMSTest::ReadyStateChanged() {
  WebMediaPlayer::ReadyState state = player_->GetReadyState();
  DoReadyStateChanged(state);
  if (state == WebMediaPlayer::ReadyState::kReadyStateHaveMetadata &&
      !player_->HasAudio()) {
    const auto& size = player_->NaturalSize();
    EXPECT_GT(size.width(), 0);
    EXPECT_GT(size.height(), 0);
  }
  if (state == WebMediaPlayer::ReadyState::kReadyStateHaveEnoughData)
    player_->Play();
}

void WebMediaPlayerMSTest::SetCcLayer(cc::Layer* layer) {
  // Make sure that the old layer is still alive, see https://crbug.com/705448.
  if (layer_set_)
    EXPECT_TRUE(layer_);
  layer_set_ = layer ? true : false;

  layer_ = layer;
  if (layer) {
    compositor_->SetVideoFrameProviderClient(submitter_ptr_);
  }
  DoSetCcLayer(!!layer);
}

void WebMediaPlayerMSTest::StopUsingProvider() {
  if (rendering_)
    StopRendering();
}

void WebMediaPlayerMSTest::StartRendering() {
  if (!rendering_) {
    rendering_ = true;
    scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
        FROM_HERE, blink::BindOnce(&WebMediaPlayerMSTest::RenderFrame,
                                   weak_factory_.GetWeakPtr()));
  }
  DoStartRendering();
}

void WebMediaPlayerMSTest::StopRendering() {
  rendering_ = false;
  DoStopRendering();
}

void WebMediaPlayerMSTest::DidReceiveFrame() {
  if (background_rendering_)
    DoDidReceiveFrame();
}

void WebMediaPlayerMSTest::RenderFrame() {
  if (!rendering_ || !compositor_)
    return;

  // Advance the clock by 100 milliseconds for each RenderFrame call.
  task_environment_.AdvanceClock(base::Milliseconds(100));

  base::TimeTicks now = base::TimeTicks::Now();
  deadline_min_ = now + base::Seconds(1.0 / 60.0);
  deadline_max_ = deadline_min_ + base::Seconds(1.0 / 60.0);

  // Background rendering is different from stop rendering. The rendering loop
  // is still running but we do not ask frames from |compositor_|. And
  // background rendering is not initiated from |compositor_|.
  if (!background_rendering_) {
    compositor_->UpdateCurrentFrame(deadline_min_, deadline_max_);
    auto frame = compositor_->GetCurrentFrame();
    compositor_->PutCurrentFrame();
  }
  scheduler::GetSingleThreadTaskRunnerForTesting()->PostDelayedTask(
      FROM_HERE,
      blink::BindOnce(&WebMediaPlayerMSTest::RenderFrame,
                      weak_factory_.GetWeakPtr()),
      base::Seconds(1.0 / 60.0));
}

void WebMediaPlayerMSTest::SizeChanged() {
  gfx::Size frame_size = compositor_->GetMetadata().natural_size;
  CheckSizeChanged(frame_size);
}

void WebMediaPlayerMSTest::TestGetVideoFramePresentationMetadata(
    bool algorithm_enabled) {
  InitializeWebMediaPlayerMS();

  MockMediaStreamVideoRenderer* provider =
      LoadAndGetFrameProvider(algorithm_enabled);

  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0, kTestBrake, 33, kTestBrake, 66, kTestBrake});
  provider->QueueFrames(timestamps);

  // Chain calls to video.rVFC.
  int num_frames = 3;
  player_->RequestVideoFrameCallback();

  // Verify that the presentation frame counter is monotonically increasing.
  // Queue up a rVFC call immediately after each frame.
  int last_frame_counter = -1;
  EXPECT_CALL(*this, OnRequestVideoFrameCallback())
      .Times(num_frames)
      .WillRepeatedly([&]() {
        auto metadata = player_->GetVideoFramePresentationMetadata();
        EXPECT_GT((int)metadata->presented_frames, last_frame_counter);
        last_frame_counter = metadata->presented_frames;
        player_->RequestVideoFrameCallback();
      });

  // Wait for each of the frame/kTestBreak pairs.
  while (num_frames--) {
    // Advance the clock by 10 milliseconds before each frame is retrieved to
    // emulate real system clock behavior.
    task_environment_.AdvanceClock(base::Milliseconds(10));
    message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  }
  testing::Mock::VerifyAndClearExpectations(this);
}

void WebMediaPlayerMSTest::TestRequestFrameCallbackWithVideoFrameMetadata(
    bool algorithm_enabled) {
  InitializeWebMediaPlayerMS();

  MockMediaStreamVideoRenderer* provider =
      LoadAndGetFrameProvider(algorithm_enabled);

  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0, 33, kTestBrake, 66, 100, 133, 166});
  provider->QueueFrames(timestamps);

  // Verify a basic call to rVFC
  player_->RequestVideoFrameCallback();
  EXPECT_CALL(*this, OnRequestVideoFrameCallback()).Times(1);
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);

  auto metadata = player_->GetVideoFramePresentationMetadata();

  EXPECT_GT(metadata->presentation_time, base::TimeTicks());
  EXPECT_GE(metadata->expected_display_time, metadata->presentation_time);
  testing::Mock::VerifyAndClearExpectations(this);

  // Make sure multiple calls to rVFC only result in one call per frame to
  // OnRVFC.
  player_->RequestVideoFrameCallback();
  player_->RequestVideoFrameCallback();
  player_->RequestVideoFrameCallback();

  EXPECT_CALL(*this, OnRequestVideoFrameCallback()).Times(1);
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  testing::Mock::VerifyAndClearExpectations(this);
}

void WebMediaPlayerMSTest::MapTimestampsToRenderTimeTicks(
    const std::vector<base::TimeDelta>& timestamps,
    std::vector<base::TimeTicks>* wall_clock_times) {
  base::AutoLock lock(compositor_->current_frame_lock_);
  compositor_->MapTimestampsToRenderTimeTicks(timestamps, wall_clock_times);
}

void WebMediaPlayerMSTest::RunCompositorTaskRunner() {
  base::RunLoop run_loop;
  compositor_->video_frame_compositor_task_runner_->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TEST_P(WebMediaPlayerMSTest, NoDataDuringLoadForVideo) {
  InitializeWebMediaPlayerMS();
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata))
      .Times(0);
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData))
      .Times(0);

  LoadAndGetFrameProvider(true);

  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
}

TEST_P(WebMediaPlayerMSTest, NoWaitForFrameForAudio) {
  InitializeWebMediaPlayerMS();
  is_audio_element_ = true;
  auto audio_renderer = base::MakeRefCounted<MockMediaStreamAudioRenderer>();
  render_factory_->set_audio_renderer(audio_renderer);
  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveNothing));

  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));

  player_->Load(WebMediaPlayer::kLoadTypeURL, WebMediaPlayerSource(),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);

  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
}

// Test that OnPictureInPictureStateChange is not called for audio elements.
// This test explicitly sets display type to picture in picture, for an audio
// element, for testing purposes only (See crbug.com/1403547 for reference).
TEST_P(WebMediaPlayerMSTest, PictureInPictureStateChangeNotCalled) {
  InitializeWebMediaPlayerMS();
  is_audio_element_ = true;
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(true);

  Vector<int> timestamps({0, 33, 66, 100, 133, 166, 200, 233, 266, 300, 333,
                          366, 400, 433, 466, 500, 533, 566, 600});
  provider->QueueFrames(timestamps);

  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this, GetDisplayType())
      .WillRepeatedly(
          Return(WebMediaPlayer::DisplayType::kVideoPictureInPicture));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  EXPECT_CALL(*this,
              CheckSizeChanged(gfx::Size(kStandardWidth, kStandardHeight)));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  const gfx::Size& natural_size = player_->NaturalSize();
  EXPECT_EQ(kStandardWidth, natural_size.width());
  EXPECT_EQ(kStandardHeight, natural_size.height());
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
  EXPECT_CALL(*this, DoOnPictureInPictureStateChange()).Times(0);
}

TEST_P(WebMediaPlayerMSTest, NoWaitForFrameForAudioOnly) {
  InitializeWebMediaPlayerMS();
  render_factory_->set_support_video_renderer(false);
  auto audio_renderer = base::MakeRefCounted<MockMediaStreamAudioRenderer>();
  render_factory_->set_audio_renderer(audio_renderer);
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  LoadAndGetFrameProvider(true);
  EXPECT_CALL(*this, DoSetCcLayer(false));
}

TEST_P(WebMediaPlayerMSTest, CurrentTimeFollowsPlaybackState) {
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(true);

  EXPECT_EQ(0.0, player_->CurrentTime());

  player_->Play();
  task_environment_.AdvanceClock(base::Seconds(2));
  EXPECT_EQ(2.0, player_->CurrentTime());

  player_->Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  task_environment_.AdvanceClock(base::Seconds(2));
  EXPECT_EQ(2.0, player_->CurrentTime());

  player_->Play();
  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_EQ(3.0, player_->CurrentTime());
}

TEST_P(WebMediaPlayerMSTest, Playing_Normal) {
  // This test sends a bunch of normal frames with increasing timestamps
  // and verifies that they are produced by WebMediaPlayerMS in appropriate
  // order.

  InitializeWebMediaPlayerMS();

  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(true);

  Vector<int> timestamps({0, 33, 66, 100, 133, 166, 200, 233, 266, 300, 333,
                          366, 400, 433, 466, 500, 533, 566, 600});
  provider->QueueFrames(timestamps);

  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  EXPECT_CALL(*this,
              CheckSizeChanged(gfx::Size(kStandardWidth, kStandardHeight)));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  const gfx::Size& natural_size = player_->NaturalSize();
  EXPECT_EQ(kStandardWidth, natural_size.width());
  EXPECT_EQ(kStandardHeight, natural_size.height());
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
}

TEST_P(WebMediaPlayerMSTest, PlayThenPause) {
  InitializeWebMediaPlayerMS();
  const bool opaque_frame = testing::get<0>(GetParam());
  const bool odd_size_frame = testing::get<1>(GetParam());
  // In the middle of this test, WebMediaPlayerMS::pause will be called, and we
  // are going to verify that during the pause stage, a frame gets freezed, and
  // cc::VideoFrameProviderClient should also be paused.
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(false);

  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0,   33,  66,  100, 133, kTestBrake, 166,
                          200, 233, 266, 300, 333, 366,        400,
                          433, 466, 500, 533, 566, 600});
  provider->QueueFrames(timestamps, opaque_frame, odd_size_frame);

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  gfx::Size frame_size =
      gfx::Size(kStandardWidth - (odd_size_frame ? kOddSizeOffset : 0),
                kStandardHeight - (odd_size_frame ? kOddSizeOffset : 0));
  EXPECT_CALL(*this, CheckSizeChanged(frame_size));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  testing::Mock::VerifyAndClearExpectations(this);

  // Here we call pause, and expect a freezing frame.
  EXPECT_CALL(*submitter_ptr_, StopRendering());

  player_->Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  auto prev_frame = compositor_->GetCurrentFrame();
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  auto after_frame = compositor_->GetCurrentFrame();
  EXPECT_EQ(prev_frame->timestamp(), after_frame->timestamp());
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
}

TEST_P(WebMediaPlayerMSTest, PlayThenPauseThenPlay) {
  InitializeWebMediaPlayerMS();
  const bool opaque_frame = testing::get<0>(GetParam());
  const bool odd_size_frame = testing::get<1>(GetParam());
  // Similary to PlayAndPause test above, this one focuses on testing that
  // WebMediaPlayerMS can be resumed after a period of paused status.
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(false);

  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0,   33,         66,  100, 133, kTestBrake, 166,
                          200, 233,        266, 300, 333, 366,        400,
                          433, kTestBrake, 466, 500, 533, 566,        600});
  provider->QueueFrames(timestamps, opaque_frame, odd_size_frame);

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  gfx::Size frame_size =
      gfx::Size(kStandardWidth - (odd_size_frame ? kOddSizeOffset : 0),
                kStandardHeight - (odd_size_frame ? kOddSizeOffset : 0));
  EXPECT_CALL(*this, CheckSizeChanged(frame_size));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  testing::Mock::VerifyAndClearExpectations(this);

  // Here we call pause, and expect a freezing frame.
  EXPECT_CALL(*submitter_ptr_, StopRendering());

  player_->Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  auto prev_frame = compositor_->GetCurrentFrame();
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  auto after_frame = compositor_->GetCurrentFrame();
  EXPECT_EQ(prev_frame->timestamp(), after_frame->timestamp());
  testing::Mock::VerifyAndClearExpectations(this);

  // We resume the player, and expect rendering can continue.
  EXPECT_CALL(*submitter_ptr_, StartRendering());

  player_->Play();
  prev_frame = compositor_->GetCurrentFrame();
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  after_frame = compositor_->GetCurrentFrame();
  EXPECT_NE(prev_frame->timestamp(), after_frame->timestamp());
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
}

// During this test, we check that when we send rotated video frames, it applies
// to player's natural size.
TEST_P(WebMediaPlayerMSTest, RotationChange) {
  InitializeWebMediaPlayerMS();
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(true);

  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0, kTestBrake});
  provider->QueueFrames(timestamps, false, false, 17, media::VIDEO_ROTATION_90);
  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  // Expect SizeChanged happens 3 times for the 3 rotation changes because the
  // natural size changes on each rotation change. However, CheckSizeChanged
  // checks the compositor size, which is pre-rotation and is the same for the
  // 3 rotation changes.
  EXPECT_CALL(*this,
              CheckSizeChanged(gfx::Size(kStandardWidth, kStandardHeight)))
      .Times(3);
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  // Advance the clock by 100 milliseconds to emulate real clock timing.
  task_environment_.AdvanceClock(base::Milliseconds(100));
  // The exact ordering of delayed vs non-delayed tasks is not defined.
  // Make sure we run all non-delayed tasks (E.G. CheckForFrameChanges) before
  // testing state.
  base::RunLoop().RunUntilIdle();
  gfx::Size natural_size = player_->NaturalSize();
  // Check that height and width are flipped.
  EXPECT_EQ(kStandardHeight, natural_size.width());
  EXPECT_EQ(kStandardWidth, natural_size.height());

  // Change rotation.
  timestamps = Vector<int>({33, kTestBrake});
  provider->QueueFrames(timestamps, false, false, 17, media::VIDEO_ROTATION_0);
  EXPECT_CALL(*submitter_ptr_, SetTransform(media::kNoTransformation));
  // Kickstart the Provider InjectFrame as that task may not be running
  // anymore. This is needed now as we switched to mock clock.
  provider->InjectFrame();
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  // Advance the clock by 100 milliseconds to emulate real clock timing.
  task_environment_.AdvanceClock(base::Milliseconds(100));
  base::RunLoop().RunUntilIdle();
  natural_size = player_->NaturalSize();
  EXPECT_EQ(kStandardHeight, natural_size.height());
  EXPECT_EQ(kStandardWidth, natural_size.width());

  // Change rotation again.
  // Enable rendering again as we turned it off above.
  SetRendering(/*rendering=*/true);
  timestamps = Vector<int>({66, kTestBrake});
  provider->QueueFrames(timestamps, false, false, 17, media::VIDEO_ROTATION_90);
  EXPECT_CALL(
      *submitter_ptr_,
      SetTransform(media::VideoTransformation(media::VIDEO_ROTATION_90)));
  // Kickstart the Provider InjectFrame as that task may not be running
  // anymore. This is needed now as we switched to mock clock.
  provider->InjectFrame();
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  // Advance the clock by 100 milliseconds to emulate real clock timing.
  task_environment_.AdvanceClock(base::Milliseconds(100));
  base::RunLoop().RunUntilIdle();
  natural_size = player_->NaturalSize();
  EXPECT_EQ(kStandardHeight, natural_size.width());
  EXPECT_EQ(kStandardWidth, natural_size.height());

  testing::Mock::VerifyAndClearExpectations(this);
  EXPECT_CALL(*this, DoSetCcLayer(false));

  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
}

// During this test, we check that web layer changes opacity according to the
// given frames.
TEST_P(WebMediaPlayerMSTest, OpacityChange) {
  InitializeWebMediaPlayerMS();
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(true);

  // Push one opaque frame.
  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0, kTestBrake});
  provider->QueueFrames(timestamps, true);

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  EXPECT_CALL(*this,
              CheckSizeChanged(gfx::Size(kStandardWidth, kStandardHeight)));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  // The exact ordering of delayed vs non-delayed tasks is not defined.
  // Make sure we run all non-delayed tasks before testing state.
  base::RunLoop().RunUntilIdle();

  // Push one transparent frame.
  timestamps = Vector<int>({33, kTestBrake});
  provider->QueueFrames(timestamps, false);
  EXPECT_CALL(*surface_layer_bridge_ptr_, SetContentsOpaque(false));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  base::RunLoop().RunUntilIdle();

  // Push another transparent frame.
  timestamps = Vector<int>({66, kTestBrake});
  provider->QueueFrames(timestamps, true);
  EXPECT_CALL(*surface_layer_bridge_ptr_, SetContentsOpaque(true));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  base::RunLoop().RunUntilIdle();

  testing::Mock::VerifyAndClearExpectations(this);
  EXPECT_CALL(*this, DoSetCcLayer(false));
  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
}

TEST_P(WebMediaPlayerMSTest, BackgroundRendering) {
  // During this test, we will switch to background rendering mode, in which
  // WebMediaPlayerMS::pause does not get called, but
  // cc::VideoFrameProviderClient simply stops asking frames from
  // WebMediaPlayerMS without an explicit notification. We should expect that
  // WebMediaPlayerMS can digest old frames, rather than piling frames up and
  // explode.
  InitializeWebMediaPlayerMS();
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(true);

  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0,   33,         66,  100, 133, kTestBrake, 166,
                          200, 233,        266, 300, 333, 366,        400,
                          433, kTestBrake, 466, 500, 533, 566,        600});
  provider->QueueFrames(timestamps);

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  gfx::Size frame_size = gfx::Size(kStandardWidth, kStandardHeight);
  EXPECT_CALL(*this, CheckSizeChanged(frame_size));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  testing::Mock::VerifyAndClearExpectations(this);

  // Switch to background rendering, expect rendering to continue for all the
  // frames between kTestBrake frames.
  EXPECT_CALL(*submitter_ptr_, DidReceiveFrame()).Times(testing::AtLeast(1));

  SetBackgroundRendering(true);
  auto prev_frame = compositor_->GetCurrentFrame();
  // Advance the clock by 10 milliseconds to emulate the real system clock.
  task_environment_.AdvanceClock(base::Milliseconds(10));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  auto after_frame = compositor_->GetCurrentFrame();
  EXPECT_NE(prev_frame->timestamp(), after_frame->timestamp());

  // Switch to foreground rendering.
  SetBackgroundRendering(false);
  prev_frame = compositor_->GetCurrentFrame();
  // Advance the clock by 10 milliseconds to emulate the real system clock.
  task_environment_.AdvanceClock(base::Milliseconds(10));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  after_frame = compositor_->GetCurrentFrame();
  EXPECT_NE(prev_frame->timestamp(), after_frame->timestamp());
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
}

TEST_P(WebMediaPlayerMSTest, FrameSizeChange) {
  // During this test, the frame size of the input changes.
  // We need to make sure, when sizeChanged() gets called, new size should be
  // returned by GetMetadata().
  InitializeWebMediaPlayerMS();
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(true);

  Vector<int> timestamps({0, 33, 66, 100, 133, 166, 200, 233, 266, 300, 333,
                          366, 400, 433, 466, 500, 533, 566, 600});
  provider->QueueFrames(timestamps, false, false, 7);

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  EXPECT_CALL(*this,
              CheckSizeChanged(gfx::Size(kStandardWidth, kStandardHeight)));
  EXPECT_CALL(*this, CheckSizeChanged(
                         gfx::Size(kStandardWidth * 2, kStandardHeight * 2)));
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
}

// Tests that MappableSharedImageVideoFramePool is called in the expected
// sequence.
TEST_P(WebMediaPlayerMSTest, CreateHardwareFrames) {
  InitializeWebMediaPlayerMS();
  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(false);
  SetMappableSharedImagePoolForTesting();

  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0, kTestBrake});
  provider->QueueFrames(timestamps);
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);

  ASSERT_EQ(1u, frame_ready_cbs_.size());
  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*submitter_ptr_, StartRendering());
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData));
  EXPECT_CALL(*this, CheckSizeChanged(provider->get_standard_size()));

  // Run all the tasks that will assign current frame in
  // WebMediaPlayerMSCompositor.
  std::move(frame_ready_cbs_[0]).Run();
  base::RunLoop().RunUntilIdle();

  auto frame = compositor_->GetCurrentFrame();
  ASSERT_TRUE(frame);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_CALL(*this, DoSetCcLayer(false));
  EXPECT_CALL(*submitter_ptr_, StopUsingProvider());
}
#if BUILDFLAG(IS_ANDROID)
TEST_P(WebMediaPlayerMSTest, HiddenPlayerTests) {
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(true);

  // Hidden status should not affect playback.
  delegate_.set_page_hidden(true);
  player_->Play();
  EXPECT_FALSE(player_->Paused());

  // A hidden player should start still be playing upon shown.
  delegate_.set_page_hidden(false);
  player_->OnPageShown();
  EXPECT_FALSE(player_->Paused());

  // A hidden event should not pause the player.
  delegate_.set_page_hidden(true);
  player_->OnPageHidden();
  EXPECT_FALSE(player_->Paused());

  // A user generated pause() should clear the automatic resumption.
  player_->Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  delegate_.set_page_hidden(false);
  player_->OnPageShown();
  EXPECT_TRUE(player_->Paused());

  // A user generated play() should start playback.
  player_->Play();
  EXPECT_FALSE(player_->Paused());

  // An OnSuspendRequested() without forced suspension should do nothing.
  player_->OnIdleTimeout();
  EXPECT_FALSE(player_->Paused());

  // An OnSuspendRequested() with forced suspension should pause playback.
  player_->SuspendForFrameClosed();
  EXPECT_TRUE(player_->Paused());

  // OnShown() should restart after a forced suspension.
  player_->OnPageShown();
  EXPECT_FALSE(player_->Paused());
  EXPECT_CALL(*this, DoSetCcLayer(false));

  base::RunLoop().RunUntilIdle();
}
#endif

TEST_P(WebMediaPlayerMSTest, RequestVideoFrameCallback) {
  TestRequestFrameCallbackWithVideoFrameMetadata(/*algorithm_enabled=*/true);
}

TEST_P(WebMediaPlayerMSTest, RequestVideoFrameCallbackWithNoAlgorithm) {
  TestRequestFrameCallbackWithVideoFrameMetadata(/*algorithm_enabled=*/false);
}

TEST_P(WebMediaPlayerMSTest, RequestVideoFrameCallback_ForcesBeginFrames) {
  InitializeWebMediaPlayerMS();

  LoadAndGetFrameProvider(true);

  base::RunLoop run_loop_set;
  EXPECT_CALL(*submitter_ptr_, SetForceBeginFrames(true))
      .WillOnce(base::test::RunClosure(run_loop_set.QuitClosure()));
  player_->RequestVideoFrameCallback();
  run_loop_set.Run();

  testing::Mock::VerifyAndClearExpectations(submitter_ptr_);

  // The flag should be un-set when stop receiving callbacks.
  base::RunLoop run_loop_unset;
  EXPECT_CALL(*submitter_ptr_, SetForceBeginFrames(false))
      .WillOnce(base::test::RunClosure(run_loop_unset.QuitClosure()));
  run_loop_unset.Run();

  testing::Mock::VerifyAndClear(submitter_ptr_);
}

TEST_P(WebMediaPlayerMSTest, GetVideoFramePresentationMetadata) {
  TestGetVideoFramePresentationMetadata(/*algorithm_enabled=*/true);
}

TEST_P(WebMediaPlayerMSTest, GetVideoFramePresentationMetadataWithNoAlgorithm) {
  TestGetVideoFramePresentationMetadata(/*algorithm_enabled=*/false);
}

TEST_P(WebMediaPlayerMSTest, DuplicateFrameTimestamp) {
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(true);

  const bool opaque_frame = testing::get<0>(GetParam());
  const bool odd_size_frame = testing::get<1>(GetParam());

  gfx::Size frame_size(kStandardWidth - (odd_size_frame ? kOddSizeOffset : 0),
                       kStandardHeight - (odd_size_frame ? kOddSizeOffset : 0));

  constexpr auto kStep = base::Milliseconds(25);
  auto frame = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep);
  frame->metadata().reference_time = base::TimeTicks::Now() + kStep;
  auto frame2 = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep);
  frame2->metadata().reference_time = base::TimeTicks::Now() + kStep;
  auto frame3 = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep * 2);
  frame3->metadata().reference_time = base::TimeTicks::Now() + kStep * 2;

  compositor_->StartRendering();
  task_environment_.RunUntilIdle();
  base::TimeTicks deadline = base::TimeTicks::Now();
  // Call UpdateCurrentFrame() to initialize last_deadline_max_ in
  // WebMediaPlayerMSCompositor.
  EXPECT_TRUE(compositor_->UpdateCurrentFrame(deadline, deadline + kStep));

  compositor_->EnqueueFrame(std::move(frame), true);
  compositor_->EnqueueFrame(std::move(frame2), true);
  compositor_->EnqueueFrame(std::move(frame3), true);

  deadline += kStep;  // Don't start deadline at zero.

  for (int i = 1; i <= 2; ++i) {
    EXPECT_TRUE(compositor_->UpdateCurrentFrame(deadline, deadline + kStep));
    deadline += kStep;
    frame = compositor_->GetCurrentFrame();
    EXPECT_EQ(frame->timestamp(), kStep * i);
    compositor_->PutCurrentFrame();
  }

  compositor_->StopRendering();
  task_environment_.RunUntilIdle();
}

TEST_P(WebMediaPlayerMSTest, HandlesArbitraryTimestampConversions) {
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(true);

  const bool opaque_frame = testing::get<0>(GetParam());
  const bool odd_size_frame = testing::get<1>(GetParam());

  gfx::Size frame_size(kStandardWidth - (odd_size_frame ? kOddSizeOffset : 0),
                       kStandardHeight - (odd_size_frame ? kOddSizeOffset : 0));

  constexpr auto kStep = base::Milliseconds(25);
  auto frame = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep);
  frame->metadata().reference_time = base::TimeTicks::Now() + kStep;
  frame->metadata().frame_duration = kStep - base::Microseconds(1);
  auto frame2 = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep * 2);
  frame2->metadata().reference_time = base::TimeTicks::Now() + kStep * 2;
  frame2->metadata().frame_duration = kStep - base::Microseconds(1);

  compositor_->StartRendering();
  task_environment_.RunUntilIdle();
  base::TimeTicks deadline = base::TimeTicks::Now();
  // Call UpdateCurrentFrame() to initialize last_deadline_max_ in
  // WebMediaPlayerMSCompositor.
  EXPECT_TRUE(compositor_->UpdateCurrentFrame(deadline, deadline + kStep));

  compositor_->EnqueueFrame(std::move(frame), true);
  compositor_->EnqueueFrame(std::move(frame2), true);

  deadline += kStep;  // Don't start deadline at zero.

  for (int i = 1; i <= 2; ++i) {
    EXPECT_TRUE(compositor_->UpdateCurrentFrame(deadline, deadline + kStep));
    deadline += kStep;
    frame = compositor_->GetCurrentFrame();
    EXPECT_EQ(frame->timestamp(), kStep * i);
    compositor_->PutCurrentFrame();
  }

  compositor_->StopRendering();
  task_environment_.RunUntilIdle();
}

TEST_P(WebMediaPlayerMSTest, HandlesTimestampMappingForUnknownFrame) {
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(/*algorithm_enabled=*/true);
  ASSERT_TRUE(compositor_);

  const gfx::Size frame_size(kStandardWidth, kStandardHeight);
  constexpr auto kTimestamp1 = base::Milliseconds(10);
  const base::TimeTicks kReferenceTime1 =
      task_environment_.GetMockTickClock()->NowTicks();

  auto frame1 = media::VideoFrame::CreateZeroInitializedFrame(
      media::PIXEL_FORMAT_I420, frame_size, gfx::Rect(frame_size), frame_size,
      kTimestamp1);
  frame1->metadata().reference_time = kReferenceTime1;
  compositor_->EnqueueFrame(std::move(frame1), /*is_copy=*/false);

  constexpr auto kTimestamp2 = base::Milliseconds(15);
  // Advance the clock to get a different reference time.
  task_environment_.AdvanceClock(base::Milliseconds(5));
  const base::TimeTicks kReferenceTime2 =
      task_environment_.GetMockTickClock()->NowTicks();
  auto frame2 = media::VideoFrame::CreateZeroInitializedFrame(
      media::PIXEL_FORMAT_I420, frame_size, gfx::Rect(frame_size), frame_size,
      kTimestamp2);
  frame2->metadata().reference_time = kReferenceTime2;
  compositor_->EnqueueFrame(std::move(frame2), /*is_copy=*/false);

  // Run the compositor task runner to process the enqueued frames.
  RunCompositorTaskRunner();

  constexpr auto kTimestampToMap = base::Milliseconds(20);
  std::vector<base::TimeDelta> timestamps_to_map = {kTimestampToMap};
  std::vector<base::TimeTicks> wall_clock_times;

  MapTimestampsToRenderTimeTicks(timestamps_to_map, &wall_clock_times);

  ASSERT_EQ(1u, wall_clock_times.size());
  // It should use frame2 as reference, since it's closer.
  const base::TimeTicks expected_reference_time =
      kReferenceTime2 + (kTimestampToMap - kTimestamp2);
  EXPECT_EQ(expected_reference_time, wall_clock_times[0]);
}

TEST_P(WebMediaPlayerMSTest, OutOfOrderEnqueue) {
  // The frame count expectations below assume presentation-time counting.
  base::test::ScopedFeatureList features(kMediaStreamCountFramesWhenPresented);
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(true);

  const bool opaque_frame = testing::get<0>(GetParam());
  const bool odd_size_frame = testing::get<1>(GetParam());

  gfx::Size frame_size(kStandardWidth - (odd_size_frame ? kOddSizeOffset : 0),
                       kStandardHeight - (odd_size_frame ? kOddSizeOffset : 0));

  constexpr auto kStep = base::Milliseconds(25);
  auto frame = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep);
  frame->metadata().reference_time = base::TimeTicks::Now() + kStep;
  auto frame2 = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep * 2);
  frame2->metadata().reference_time = base::TimeTicks::Now() + kStep * 2;
  auto frame3 = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, kStep * 3);
  frame3->metadata().reference_time = base::TimeTicks::Now() + kStep * 3;

  compositor_->StartRendering();
  task_environment_.RunUntilIdle();
  base::TimeTicks deadline = base::TimeTicks::Now();
  // Call UpdateCurrentFrame() to initialize last_deadline_max_ in
  // WebMediaPlayerMSCompositor.
  EXPECT_TRUE(compositor_->UpdateCurrentFrame(deadline, deadline + kStep));

  compositor_->EnqueueFrame(std::move(frame), true);
  compositor_->EnqueueFrame(std::move(frame3), true);
  compositor_->EnqueueFrame(std::move(frame2), true);

  // Frames 1, 3 should be dropped.
  deadline += kStep;  // Don't start deadline at zero.

  // Return value may be true or false depending on if surface layer is used.
  compositor_->UpdateCurrentFrame(deadline, deadline + kStep);

  frame = compositor_->GetCurrentFrame();
  ASSERT_TRUE(!!frame);
  EXPECT_EQ(frame->timestamp(), kStep * 2);
  compositor_->PutCurrentFrame();

  // Frames 1 and 3 were discarded by the buffer reset, frame 2 was presented.
  EXPECT_EQ(compositor_->total_frame_count(), 3u);
  EXPECT_EQ(compositor_->dropped_frame_count(), 2u);

  compositor_->StopRendering();
  task_environment_.RunUntilIdle();

  // The reset path also posted frame 2 to the compositor thread; that task
  // finds it already presented and must not count it again.
  EXPECT_EQ(compositor_->total_frame_count(), 3u);
}

TEST_P(WebMediaPlayerMSTest, ValidPreferredInterval) {
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(true);

  const bool opaque_frame = testing::get<0>(GetParam());
  const bool odd_size_frame = testing::get<1>(GetParam());

  gfx::Size frame_size(kStandardWidth - (odd_size_frame ? kOddSizeOffset : 0),
                       kStandardHeight - (odd_size_frame ? kOddSizeOffset : 0));

  auto frame = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, base::Seconds(10));

  compositor_->EnqueueFrame(std::move(frame), true);
  base::RunLoop().RunUntilIdle();
  EXPECT_GE(compositor_->GetPreferredRenderInterval(), base::TimeDelta());

  frame = media::VideoFrame::CreateZeroInitializedFrame(
      opaque_frame ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A,
      frame_size, gfx::Rect(frame_size), frame_size, base::Seconds(1));
  compositor_->EnqueueFrame(std::move(frame), true);
  base::RunLoop().RunUntilIdle();
  EXPECT_GE(compositor_->GetPreferredRenderInterval(), base::TimeDelta());
}

TEST_P(WebMediaPlayerMSTest, OnContextLost) {
  InitializeWebMediaPlayerMS();
  LoadAndGetFrameProvider(true);

  gfx::Size frame_size(320, 240);
  auto non_gpu_frame = media::VideoFrame::CreateZeroInitializedFrame(
      media::PIXEL_FORMAT_I420, frame_size, gfx::Rect(frame_size), frame_size,
      base::Seconds(10));
  compositor_->EnqueueFrame(non_gpu_frame, true);
  base::RunLoop().RunUntilIdle();
  // frame without gpu resource should be remained even though context is lost
  compositor_->OnContextLost();
  EXPECT_EQ(non_gpu_frame, compositor_->GetCurrentFrame());

  // Setting some default usage in order to get a mappable shared image.
  const auto si_usage = gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
                        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;
  // Create a mappable shared image.
  auto shared_image = test_sii_->CreateSharedImage(
      {viz::MultiPlaneFormat::kNV12, frame_size, gfx::ColorSpace(),
       gpu::SharedImageUsageSet(si_usage), "WebMediaPlayerMSTest"},
      gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ);
  auto gpu_frame = media::VideoFrame::WrapMappableSharedImage(
      std::move(shared_image), test_sii_->GenVerifiedSyncToken(),
      base::NullCallback(), gfx::Rect(frame_size), frame_size,
      base::TimeDelta());

  compositor_->EnqueueFrame(gpu_frame, true);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(compositor_->total_frame_count(), 2u);
  // frame with gpu resource should be reset if context is lost
  compositor_->OnContextLost();
  EXPECT_NE(gpu_frame, compositor_->GetCurrentFrame());
  // The synthesized black frame is not a frame from the source.
  EXPECT_EQ(compositor_->total_frame_count(), 2u);
}

TEST_P(WebMediaPlayerMSTest,
       ReplaceCurrentFrameWithACopyHandlesPlayerShutdownDuringCopy) {
  class ContextProviderTestingPlatform : public TestingPlatformSupport {
   public:
    explicit ContextProviderTestingPlatform(base::OnceClosure on_query)
        : on_query_(std::move(on_query)) {}

    scoped_refptr<viz::RasterContextProvider> SharedMainThreadContextProvider()
        override {
      std::move(on_query_).Run();
      return nullptr;
    }

   private:
    base::OnceClosure on_query_;
  };

  EnqueueMappableGpuFrame();

  bool compositor_destroyed = false;
  ScopedTestingPlatformSupport<ContextProviderTestingPlatform,
                               base::OnceClosure>
      platform(base::BindLambdaForTesting([&]() {
        ShutdownPlayerAndWaitForCompositorDestruction(compositor_destroyed);
      }));

  compositor_->ReplaceCurrentFrameWithACopy();
  EXPECT_TRUE(compositor_destroyed);
}

TEST_P(WebMediaPlayerMSTest,
       ReplaceCurrentFrameWithACopyHandlesPlayerShutdownDuringRasterCopy) {
  class ShutdownOnCopyRasterInterface : public viz::TestRasterInterface {
   public:
    explicit ShutdownOnCopyRasterInterface(base::OnceClosure on_copy)
        : on_copy_(std::move(on_copy)) {}

    void CopySharedImage(const gpu::Mailbox& source_mailbox,
                         const gpu::Mailbox& dest_mailbox,
                         GLint xoffset,
                         GLint yoffset,
                         GLint x,
                         GLint y,
                         GLsizei width,
                         GLsizei height) override {
      if (on_copy_) {
        std::move(on_copy_).Run();
      }
    }

   private:
    base::OnceClosure on_copy_;
  };

  class ContextProviderTestingPlatform : public TestingPlatformSupport {
   public:
    explicit ContextProviderTestingPlatform(
        scoped_refptr<viz::RasterContextProvider> provider)
        : provider_(std::move(provider)) {}

    scoped_refptr<viz::RasterContextProvider> SharedMainThreadContextProvider()
        override {
      return provider_;
    }

   private:
    scoped_refptr<viz::RasterContextProvider> provider_;
  };

  EnqueueMappableGpuFrame();

  bool compositor_destroyed = false;
  auto raster_interface = std::make_unique<ShutdownOnCopyRasterInterface>(
      base::BindLambdaForTesting([&]() {
        ShutdownPlayerAndWaitForCompositorDestruction(compositor_destroyed);
      }));
  auto context_provider =
      viz::TestContextProvider::CreateRaster(std::move(raster_interface));
  ASSERT_EQ(context_provider->BindToCurrentSequence(),
            gpu::ContextResult::kSuccess);

  ScopedTestingPlatformSupport<ContextProviderTestingPlatform,
                               scoped_refptr<viz::RasterContextProvider>>
      platform(std::move(context_provider));

  compositor_->ReplaceCurrentFrameWithACopy();
  EXPECT_TRUE(compositor_destroyed);
}

TEST_P(WebMediaPlayerMSTest, VolumeMultiplierAdjustsOutputVolume) {
  InitializeWebMediaPlayerMS();
  is_audio_element_ = true;
  auto audio_renderer = base::MakeRefCounted<MockMediaStreamAudioRenderer>();
  render_factory_->set_audio_renderer(audio_renderer);

  player_->Load(WebMediaPlayer::kLoadTypeURL, WebMediaPlayerSource(),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);

  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);

  // Setting the volume multiplier should adjust the volume sent to the audio
  // renderer.
  EXPECT_CALL(*audio_renderer, SetVolume(0.2));
  player_->SetVolumeMultiplier(0.2);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // Setting the volume after the multiplier should still take the multiplier
  // into account.
  EXPECT_CALL(*audio_renderer, SetVolume(0.1));
  player_->SetVolume(0.5);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // Resetting the multiplier should take the previously set volume into
  // account.
  EXPECT_CALL(*audio_renderer, SetVolume(0.5));
  player_->SetVolumeMultiplier(1.0);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());
}

TEST_P(WebMediaPlayerMSTest, EnabledStateChangedForWebRtcAudio) {
  InitializeWebMediaPlayerMS();
  is_audio_element_ = true;
  auto audio_renderer = base::MakeRefCounted<MockMediaStreamAudioRenderer>();
  render_factory_->set_audio_renderer(audio_renderer);

  player_->Load(WebMediaPlayer::kLoadTypeURL, WebMediaPlayerSource(),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);

  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);

  // Setting the volume multiplier should adjust the volume sent to the audio
  // renderer.
  EXPECT_CALL(*audio_renderer, SetVolume(0.4));
  player_->SetVolume(0.4);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // disabled make volume 0.
  EXPECT_CALL(*audio_renderer, SetVolume(0.0));
  player_->EnabledStateChangedForWebRtcAudio(false);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // re-enable should restore volume.
  EXPECT_CALL(*audio_renderer, SetVolume(0.4));
  player_->EnabledStateChangedForWebRtcAudio(true);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // set multiplier should adjust volume.
  EXPECT_CALL(*audio_renderer, SetVolume(0.32));
  player_->SetVolumeMultiplier(0.8);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // calling enabled again does not change volume.
  EXPECT_CALL(*audio_renderer, SetVolume(_)).Times(0);
  player_->EnabledStateChangedForWebRtcAudio(true);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // disabled make volume 0.
  EXPECT_CALL(*audio_renderer, SetVolume(0.0));
  player_->EnabledStateChangedForWebRtcAudio(false);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // SetVolume during disabled state should not affect the renderer, but
  // change the volume internally.
  EXPECT_CALL(*audio_renderer, SetVolume(_)).Times(0);
  player_->SetVolume(0.5);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());

  // re-enable should restore volume that was set while disabled.
  EXPECT_CALL(*audio_renderer, SetVolume(0.4));
  player_->EnabledStateChangedForWebRtcAudio(true);
  testing::Mock::VerifyAndClearExpectations(audio_renderer.get());
}

TEST_P(WebMediaPlayerMSTest, ReparentFrameSinkHierarchy) {
  InitializeWebMediaPlayerMS();

  MockMediaStreamVideoRenderer* provider = LoadAndGetFrameProvider(true);
  const int kTestBrake = static_cast<int>(FrameType::TEST_BRAKE);
  Vector<int> timestamps({0, kTestBrake});

  provider->QueueFrames(timestamps);
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);

  EXPECT_CALL(*surface_layer_bridge_ptr_, ReparentFrameSinkHierarchy(_));
  viz::FrameSinkId new_id(1, 2);
  player_->ReparentFrameSinkHierarchy(new_id);
}

MediaStreamComponent* CreateTestAudioComponent(const String& id) {
  auto* source = MakeGarbageCollected<MediaStreamSource>(
      id, MediaStreamSource::kTypeAudio, id, /*remote=*/false,
      /*platform_source=*/nullptr);
  return MakeGarbageCollected<MediaStreamComponentImpl>(
      id, source,
      std::make_unique<MediaStreamAudioTrack>(/*is_local_track=*/true));
}

MediaStreamComponent* CreateTestVideoComponent(const String& id) {
  auto video_source = std::make_unique<MockMediaStreamVideoSource>();
  auto* video_source_ptr = video_source.get();
  auto* source = MakeGarbageCollected<MediaStreamSource>(
      id, MediaStreamSource::kTypeVideo, id, /*remote=*/false,
      std::move(video_source));
  return MakeGarbageCollected<MediaStreamComponentImpl>(
      id, source,
      std::make_unique<MediaStreamVideoTrack>(
          video_source_ptr, MediaStreamVideoSource::ConstraintsOnceCallback(),
          /*enabled=*/true));
}

TEST_P(WebMediaPlayerMSTest, ReloadAudioDuringNetworkStateChange) {
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform;
  test::MainThreadIsolate main_thread_isolate;
  // `web_view_helper` is destroyed before `player_->Shutdown()` runs in
  // `~WebMediaPlayerMSTest()`. This is safe because
  // `MediaStreamInternalFrameWrapper` holds the frame weakly and `Shutdown()`
  // never dereferences `web_frame()`.
  frame_test_helpers::WebViewHelper web_view_helper;
  web_view_helper.Initialize();
  InitializeWebMediaPlayerMS(web_view_helper.LocalMainFrame());

  auto* video_component = CreateTestVideoComponent("video_track_id");
  MediaStreamComponentVector audio_tracks;
  MediaStreamComponentVector video_tracks = {video_component};
  auto* descriptor =
      MakeGarbageCollected<MediaStreamDescriptor>(audio_tracks, video_tracks);

  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveNothing));
  player_->Load(WebMediaPlayer::kLoadTypeMediaStream,
                WebMediaPlayerSource(WebMediaStream(descriptor)),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);
  testing::Mock::VerifyAndClearExpectations(this);

  auto* audio_component_1 = CreateTestAudioComponent("audio_track_1");
  auto* audio_component_2 = CreateTestAudioComponent("audio_track_2");
  auto* audio_component_3 = CreateTestAudioComponent("audio_track_3");

  auto first_renderer =
      base::MakeRefCounted<NiceMock<MockMediaStreamAudioRenderer>>();
  auto second_renderer =
      base::MakeRefCounted<NiceMock<MockMediaStreamAudioRenderer>>();
  auto third_renderer =
      base::MakeRefCounted<NiceMock<MockMediaStreamAudioRenderer>>();
  auto fourth_renderer =
      base::MakeRefCounted<NiceMock<MockMediaStreamAudioRenderer>>();

  render_factory_->set_audio_renderer(first_renderer);

  bool reentered = false;
  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading))
      .Times(2)
      .WillRepeatedly([&](WebMediaPlayer::NetworkState) {
        if (reentered) {
          return;
        }
        reentered = true;
        EXPECT_TRUE(first_renderer->Started());
        render_factory_->set_audio_renderer(second_renderer);
        descriptor->RemoveComponent(audio_component_1);
        descriptor->AddComponent(audio_component_2);
      });

  descriptor->AddComponent(audio_component_1);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_TRUE(reentered);
  EXPECT_FALSE(first_renderer->Started());
  EXPECT_TRUE(second_renderer->Started());
  EXPECT_TRUE(second_renderer->Playing());

  // Verify subsequent non-reentrant track replacement also stops the active
  // renderer and starts the new one.
  render_factory_->set_audio_renderer(third_renderer);
  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  descriptor->RemoveComponent(audio_component_2);
  descriptor->AddComponent(audio_component_3);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_FALSE(second_renderer->Started());
  EXPECT_TRUE(third_renderer->Started());
  EXPECT_TRUE(third_renderer->Playing());

  // Verify ActiveStateChanged(false) stops the active audio renderer before
  // SetNetworkState(kNetworkStateIdle) so a track added during that
  // notification remains started.
  EXPECT_CALL(*this, DoNetworkStateChanged(WebMediaPlayer::kNetworkStateIdle))
      .WillOnce([&](WebMediaPlayer::NetworkState) {
        EXPECT_FALSE(third_renderer->Started());
        render_factory_->set_audio_renderer(fourth_renderer);
        descriptor->RemoveComponent(audio_component_3);
        descriptor->AddComponent(audio_component_1);
      });
  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  descriptor->SetActive(false);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_TRUE(fourth_renderer->Started());
  EXPECT_TRUE(fourth_renderer->Playing());
}

TEST_P(WebMediaPlayerMSTest, ReloadVideoDuringNetworkStateChange) {
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform;
  InitializeWebMediaPlayerMS();

  auto* video_component_1 = CreateTestVideoComponent("video_track_1");
  auto* video_component_2 = CreateTestVideoComponent("video_track_2");

  MediaStreamComponentVector audio_tracks;
  MediaStreamComponentVector video_tracks = {video_component_1};
  auto* descriptor =
      MakeGarbageCollected<MediaStreamDescriptor>(audio_tracks, video_tracks);

  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveNothing));
  player_->Load(WebMediaPlayer::kLoadTypeMediaStream,
                WebMediaPlayerSource(WebMediaStream(descriptor)),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);
  testing::Mock::VerifyAndClearExpectations(this);

  scoped_refptr<MockMediaStreamVideoRenderer> initial_provider =
      render_factory_->provider();
  ASSERT_TRUE(initial_provider);
  EXPECT_TRUE(initial_provider->Started());

  descriptor->RemoveComponent(video_component_1);
  EXPECT_FALSE(initial_provider->Started());

  scoped_refptr<MockMediaStreamVideoRenderer> first_reload_provider;
  scoped_refptr<MockMediaStreamVideoRenderer> second_reload_provider;
  bool reentered = false;
  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading))
      .Times(2)
      .WillRepeatedly([&](WebMediaPlayer::NetworkState) {
        if (reentered) {
          return;
        }
        reentered = true;
        first_reload_provider = render_factory_->provider();
        ASSERT_TRUE(first_reload_provider);
        EXPECT_TRUE(first_reload_provider->Started());
        descriptor->RemoveComponent(video_component_1);
        descriptor->AddComponent(video_component_2);
        second_reload_provider = render_factory_->provider();
      });

  descriptor->AddComponent(video_component_1);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_TRUE(reentered);
  ASSERT_TRUE(first_reload_provider);
  ASSERT_TRUE(second_reload_provider);
  EXPECT_NE(first_reload_provider, second_reload_provider);
  EXPECT_FALSE(first_reload_provider->Started());
  EXPECT_TRUE(second_reload_provider->Started());
}

TEST_P(WebMediaPlayerMSTest, AddTrackDuringInitialLoadNetworkStateChange) {
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform;
  InitializeWebMediaPlayerMS();

  auto* video_component = CreateTestVideoComponent("video_track_1");
  MediaStreamComponentVector audio_tracks;
  MediaStreamComponentVector video_tracks;
  auto* descriptor =
      MakeGarbageCollected<MediaStreamDescriptor>(audio_tracks, video_tracks);

  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading))
      .WillOnce([&](WebMediaPlayer::NetworkState) {
        descriptor->AddComponent(video_component);
      });
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveNothing));
  player_->Load(WebMediaPlayer::kLoadTypeMediaStream,
                WebMediaPlayerSource(WebMediaStream(descriptor)),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_EQ(1, render_factory_->video_renderer_creation_count());
  ASSERT_TRUE(render_factory_->provider());
  EXPECT_TRUE(render_factory_->provider()->Started());
}

TEST_P(WebMediaPlayerMSTest, AddTrackAfterEmptyStreamLoadError) {
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform;
  InitializeWebMediaPlayerMS();

  MediaStreamComponentVector audio_tracks;
  MediaStreamComponentVector video_tracks;
  auto* descriptor =
      MakeGarbageCollected<MediaStreamDescriptor>(audio_tracks, video_tracks);

  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveNothing));
  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateNetworkError));
  player_->Load(WebMediaPlayer::kLoadTypeMediaStream,
                WebMediaPlayerSource(WebMediaStream(descriptor)),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);
  testing::Mock::VerifyAndClearExpectations(this);
  EXPECT_EQ(0, render_factory_->video_renderer_creation_count());
  EXPECT_FALSE(render_factory_->provider());

  auto* video_component = CreateTestVideoComponent("video_track_1");
  EXPECT_CALL(*this,
              DoNetworkStateChanged(WebMediaPlayer::kNetworkStateLoading));
  descriptor->AddComponent(video_component);
  testing::Mock::VerifyAndClearExpectations(this);

  EXPECT_EQ(1, render_factory_->video_renderer_creation_count());
  ASSERT_TRUE(render_factory_->provider());
  EXPECT_TRUE(render_factory_->provider()->Started());
}

TEST_P(WebMediaPlayerMSTest, AutoplayMuted) {
  InitializeWebMediaPlayerMS();
  is_audio_element_ = true;
  auto audio_renderer = base::MakeRefCounted<MockMediaStreamAudioRenderer>();
  render_factory_->set_audio_renderer(audio_renderer);
  client_->set_was_always_muted(true);

  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveNothing));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveMetadata));
  EXPECT_CALL(*this,
              DoReadyStateChanged(WebMediaPlayer::kReadyStateHaveEnoughData))
      .WillOnce([&](WebMediaPlayer::ReadyState) {
        // Metadata must already be reported before reaching HaveEnoughData so
        // synchronous Play() calls on ready-state transition see the metadata.
        EXPECT_EQ(1, delegate_.metadata_change_count());
        EXPECT_FALSE(delegate_.has_audio());
        player_->Play();
        EXPECT_TRUE(audio_renderer->Playing());
      });

  player_->Load(WebMediaPlayer::kLoadTypeURL, WebMediaPlayerSource(),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);
  message_loop_controller_.RunAndWaitForStatus(media::PIPELINE_OK);

  EXPECT_EQ(1, delegate_.metadata_change_count());
  EXPECT_TRUE(player_->HasAudio());
  EXPECT_FALSE(client_->has_audio());
  EXPECT_FALSE(delegate_.has_audio());

  client_->set_was_always_muted(false);
  EXPECT_CALL(*audio_renderer, SetVolume(1.0));
  player_->SetVolume(1.0);

  EXPECT_EQ(2, delegate_.metadata_change_count());
  EXPECT_TRUE(client_->has_audio());
  EXPECT_TRUE(delegate_.has_audio());
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebMediaPlayerMSTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Bool()));
}  // namespace blink
