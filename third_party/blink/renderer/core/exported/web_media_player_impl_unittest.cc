// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/media/web_media_player_impl.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "base/trace_event/memory_dump_manager.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "cc/layers/layer.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/record_paint_canvas.h"
#include "components/viz/test/test_context_provider.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_glitch_info.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_renderer_sink.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/key_systems_impl.h"
#include "media/base/media_content_type.h"
#include "media/base/media_log.h"
#include "media/base/media_observer.h"
#include "media/base/media_switches.h"
#include "media/base/memory_dump_provider_proxy.h"
#include "media/base/mock_audio_renderer_sink.h"
#include "media/base/mock_filters.h"
#include "media/base/mock_media_log.h"
#include "media/base/renderer.h"
#include "media/base/test_data_util.h"
#include "media/base/test_helpers.h"
#include "media/cdm/clear_key_cdm_common.h"
#include "media/filters/pipeline_controller.h"
#include "media/mojo/mojom/media_metrics_provider.mojom-blink.h"
#include "media/mojo/services/media_metrics_provider.h"
#include "media/mojo/services/video_decode_stats_recorder.h"
#include "media/mojo/services/watch_time_recorder.h"
#include "media/renderers/default_decoder_factory.h"
#include "media/renderers/renderer_impl_factory.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/thread_safe_browser_interface_broker_proxy.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/platform/cross_variant_mojo_util.h"
#include "third_party/blink/public/platform/media/web_media_player_builder.h"
#include "third_party/blink/public/platform/media/web_media_player_delegate.h"
#include "third_party/blink/public/platform/web_audio_source_provider_impl.h"
#include "third_party/blink/public/platform/web_fullscreen_video_status.h"
#include "third_party/blink/public/platform/web_media_player.h"
#include "third_party/blink/public/platform/web_media_player_encrypted_media_client.h"
#include "third_party/blink/public/platform/web_media_player_source.h"
#include "third_party/blink/public/platform/web_surface_layer_bridge.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_local_frame_client.h"
#include "third_party/blink/public/web/web_testing_support.h"
#include "third_party/blink/public/web/web_view.h"
#include "third_party/blink/public/web/web_widget.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/media/buffered_data_source_host_impl.h"
#include "third_party/blink/renderer/platform/media/media_player_client.h"
#include "third_party/blink/renderer/platform/media/power_status_helper.h"
#include "third_party/blink/renderer/platform/media/resource_multi_buffer_data_provider.h"
#include "third_party/blink/renderer/platform/media/testing/mock_resource_fetch_context.h"
#include "third_party/blink/renderer/platform/media/testing/mock_web_associated_url_loader.h"
#include "third_party/blink/renderer/platform/media/video_decode_stats_reporter.h"
#include "third_party/blink/renderer/platform/media/video_frame_compositor.h"
#include "third_party/blink/renderer/platform/media/web_audio_source_provider_client.h"
#include "third_party/blink/renderer/platform/media/web_content_decryption_module_impl.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/gfx/geometry/size.h"

namespace blink {

namespace {

using ::base::test::RunClosure;
using ::base::test::RunOnceCallback;
using ::media::TestAudioConfig;
using ::media::TestVideoConfig;
using ::testing::_;
using ::testing::AnyNumber;
using ::testing::DoAll;
using ::testing::Eq;
using ::testing::Gt;
using ::testing::InSequence;
using ::testing::NiceMock;
using ::testing::NotNull;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::StrictMock;
using ::testing::WithArg;
using ::testing::WithoutArgs;

constexpr char kAudioOnlyTestFile[] = "sfx-opus-441.webm";
constexpr char kVideoOnlyTestFile[] = "bear-320x240-video-only.webm";
constexpr char kVideoAudioTestFile[] = "bear-320x240-16x9-aspect.webm";
constexpr char kEncryptedVideoOnlyTestFile[] = "bear-320x240-av_enc-v.webm";

#if BUILDFLAG(IS_WIN)
constexpr char kLastPipelineStatusUmaName[] =
    "Media.PipelineStatus.HardwareContextResetRecovery.LastPipelineStatus";
constexpr char kTimeDeltaSinceLastHardwareContextResetUmaName[] =
    "Media.PipelineStatus.HardwareContextResetRecovery."
    "TimeDeltaSinceLastHardwareContextReset";
#endif  // BUILDFLAG(IS_WIN)

constexpr base::TimeDelta kAudioOnlyTestFileDuration = base::Milliseconds(296);

enum class BackgroundBehaviorType { Page, Frame };

MATCHER(WmpiDestroyed, "") {
  return arg.contains("{\"event\":\"kWebMediaPlayerDestroyed\"}");
}

MATCHER_P2(PlaybackRateChanged, old_rate_string, new_rate_string, "") {
  return arg.contains("Effective playback rate changed from " +
                      std::string(old_rate_string) + " to " +
                      std::string(new_rate_string));
}

MATCHER(NonNullNonEmptySpan, "") {
  return arg.data() && !arg.empty();
}

class MockMediaObserver : public media::MediaObserver {
 public:
  MOCK_METHOD1(OnBecameDominantVisibleContent, void(bool));
  MOCK_METHOD1(OnMetadataChanged, void(const media::PipelineMetadata&));
  MOCK_METHOD1(OnRemotePlaybackDisabled, void(bool));
  MOCK_METHOD0(OnMediaRemotingRequested, void());
  MOCK_METHOD0(OnHlsManifestDetected, void());
  MOCK_METHOD0(OnPlaying, void());
  MOCK_METHOD0(OnPaused, void());
  MOCK_METHOD0(OnFrozen, void());
  MOCK_METHOD1(OnDataSourceInitialized, void(const GURL&));
  MOCK_METHOD1(SetClient, void(media::MediaObserverClient*));

  base::WeakPtr<MediaObserver> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MediaObserver> weak_ptr_factory_{this};
};

class MockWebMediaPlayerClient
    : public GarbageCollected<MockWebMediaPlayerClient>,
      public MediaPlayerClient {
 public:
  MockWebMediaPlayerClient() = default;

  void Trace(Visitor* visitor) const override {
    MediaPlayerClient::Trace(visitor);
  }

  MockWebMediaPlayerClient(const MockWebMediaPlayerClient&) = delete;
  MockWebMediaPlayerClient& operator=(const MockWebMediaPlayerClient&) = delete;

  MOCK_METHOD0(NetworkStateChanged, void());
  MOCK_METHOD0(ReadyStateChanged, void());
  MOCK_METHOD0(TimeChanged, void());
  MOCK_METHOD0(Repaint, void());
  MOCK_METHOD0(DurationChanged, void());
  MOCK_METHOD0(SizeChanged, void());
  MOCK_METHOD1(SetCcLayer, void(cc::Layer*));
  MOCK_METHOD1(AddTrack, void(const media::MediaTrack& track));
  MOCK_METHOD1(RemoveTrack, void(const media::MediaTrack&));
  MOCK_METHOD2(SetTrackState,
               void(const media::MediaTrack&, media::MediaTrack::State));
  MOCK_METHOD1(MediaSourceOpened, void(std::unique_ptr<WebMediaSource>));
  MOCK_METHOD2(RemotePlaybackCompatibilityChanged, void(const KURL&, bool));
  MOCK_METHOD0(WasAlwaysMuted, bool());
  MOCK_METHOD0(HasSelectedVideoTrack, bool());
  MOCK_METHOD0(GetSelectedVideoTrackId, WebMediaPlayer::TrackId());
  MOCK_METHOD0(HasNativeControls, bool());
  MOCK_METHOD0(IsAudioElement, bool());
  MOCK_CONST_METHOD0(GetDisplayType, WebMediaPlayer::DisplayType());
  MOCK_CONST_METHOD0(IsInAutoPIP, bool());
  MOCK_METHOD1(MediaRemotingStarted, void(const WebString&));
  MOCK_METHOD1(MediaRemotingStopped, void(int));
  MOCK_METHOD0(PictureInPictureStopped, void());
  MOCK_METHOD0(OnPictureInPictureStateChange, void());
  MOCK_CONST_METHOD0(CouldPlayIfEnoughData, bool());
  MOCK_METHOD0(ResumePlayback, void());
  MOCK_METHOD1(PausePlayback, void(WebMediaPlayer::PauseReason));
  MOCK_METHOD0(DidPlayerStartPlaying, void());
  MOCK_METHOD1(DidPlayerPaused, void(bool));
  MOCK_METHOD1(DidPlayerMutedStatusChange, void(bool));
  MOCK_METHOD6(DidMediaMetadataChange,
               void(bool,
                    bool,
                    media::AudioCodec,
                    media::VideoCodec,
                    media::MediaContentType,
                    bool));
  MOCK_METHOD4(DidPlayerMediaPositionStateChange,
               void(double,
                    base::TimeDelta,
                    base::TimeDelta position,
                    bool end_of_media));
  MOCK_METHOD0(DidDisableAudioOutputSinkChanges, void());
  MOCK_METHOD1(DidUseAudioServiceChange, void(bool uses_audio_service));
  MOCK_METHOD1(DidPlayerSizeChange, void(const gfx::Size&));
  MOCK_METHOD1(OnRemotePlaybackDisabled, void(bool));
  MOCK_METHOD0(OnFrameHidden, void());
  MOCK_METHOD0(OnFrameShown, void());
  MOCK_METHOD0(DidBufferUnderflow, void());
  MOCK_METHOD0(DidSeek, void());
  MOCK_METHOD2(OnFirstFrame, void(base::TimeTicks, size_t));
  MOCK_METHOD0(OnRequestVideoFrameCallback, void());
  MOCK_METHOD0(GetElementId, int());
};

class MockWebMediaPlayerEncryptedMediaClient
    : public WebMediaPlayerEncryptedMediaClient {
 public:
  MockWebMediaPlayerEncryptedMediaClient() = default;

  MockWebMediaPlayerEncryptedMediaClient(
      const MockWebMediaPlayerEncryptedMediaClient&) = delete;
  MockWebMediaPlayerEncryptedMediaClient& operator=(
      const MockWebMediaPlayerEncryptedMediaClient&) = delete;

  MOCK_METHOD2(Encrypted,
               void(media::EmeInitDataType, base::span<const uint8_t>));
  MOCK_METHOD0(DidBlockPlaybackWaitingForKey, void());
  MOCK_METHOD0(DidResumePlaybackBlockedForKey, void());
};

class MockWebMediaPlayerDelegate : public WebMediaPlayerDelegate {
 public:
  MockWebMediaPlayerDelegate() = default;
  ~MockWebMediaPlayerDelegate() override = default;

  // WebMediaPlayerDelegate implementation.
  int AddObserver(Observer* observer) override {
    DCHECK_EQ(nullptr, observer_);
    observer_ = observer;
    return player_id_;
  }

  void RemoveObserver(int player_id) override {
    DCHECK_EQ(player_id_, player_id);
    observer_ = nullptr;
  }

  MOCK_METHOD4(DidMediaMetadataChange,
               void(int, bool, bool, media::MediaContentType));

  void DidPlay(int player_id) override { DCHECK_EQ(player_id_, player_id); }

  void DidPause(int player_id, bool reached_end_of_stream) override {
    DCHECK_EQ(player_id_, player_id);
  }

  void PlayerGone(int player_id) override { DCHECK_EQ(player_id_, player_id); }

  void SetIdle(int player_id, bool is_idle) override {
    DCHECK_EQ(player_id_, player_id);
    is_idle_ = is_idle;
    is_stale_ &= is_idle;
  }

  bool IsIdle(int player_id) override {
    DCHECK_EQ(player_id_, player_id);
    return is_idle_;
  }

  void ClearStaleFlag(int player_id) override {
    DCHECK_EQ(player_id_, player_id);
    is_stale_ = false;
  }

  bool IsStale(int player_id) override {
    DCHECK_EQ(player_id_, player_id);
    return is_stale_;
  }

  bool IsPageHidden() override { return is_page_hidden_; }

  void SetIdleForTesting(bool is_idle) { is_idle_ = is_idle; }

  void SetStaleForTesting(bool is_stale) {
    is_idle_ |= is_stale;
    is_stale_ = is_stale;
  }

  // Returns true if the player does in fact expire.
  bool ExpireForTesting() {
    if (is_idle_ && !is_stale_) {
      is_stale_ = true;
      observer_->OnIdleTimeout();
    }

    return is_stale_;
  }

  void SetPageHiddenForTesting(bool is_page_hidden) {
    is_page_hidden_ = is_page_hidden;
  }

  int player_id() { return player_id_; }

 private:
  raw_ptr<Observer, DanglingUntriaged> observer_ = nullptr;
  int player_id_ = 1234;
  bool is_idle_ = false;
  bool is_stale_ = false;
  bool is_page_hidden_ = false;
};

class MockSurfaceLayerBridge : public WebSurfaceLayerBridge {
 public:
  MOCK_CONST_METHOD0(GetCcLayer, cc::Layer*());
  MOCK_CONST_METHOD0(GetFrameSinkId, const viz::FrameSinkId&());
  MOCK_CONST_METHOD0(GetSurfaceId, const viz::SurfaceId&());
  MOCK_METHOD0(ClearSurfaceId, void());
  MOCK_METHOD1(SetContentsOpaque, void(bool));
  MOCK_METHOD0(CreateSurfaceLayer, void());
  MOCK_METHOD0(ClearObserver, void());
  MOCK_METHOD0(RegisterFrameSinkHierarchy, void());
  MOCK_METHOD0(UnregisterFrameSinkHierarchy, void());
  MOCK_METHOD1(ReparentFrameSinkHierarchy, void(const viz::FrameSinkId&));
};

class MockVideoFrameCompositor : public VideoFrameCompositor {
 public:
  MockVideoFrameCompositor(
      const scoped_refptr<base::SingleThreadTaskRunner>& task_runner)
      : VideoFrameCompositor(task_runner, nullptr) {}
  ~MockVideoFrameCompositor() override = default;

  // MOCK_METHOD doesn't like OnceCallback.
  MOCK_METHOD1(SetOnFramePresentedCallback, void(OnNewFramePresentedCB));
  MOCK_METHOD1(SetIsPageVisible, void(bool));
  MOCK_METHOD0(
      GetLastPresentedFrameMetadata,
      std::unique_ptr<WebMediaPlayer::VideoFramePresentationMetadata>());
  MOCK_METHOD0(GetCurrentFrameOnAnyThread, scoped_refptr<media::VideoFrame>());
  MOCK_METHOD1(UpdateCurrentFrameIfStale,
               void(VideoFrameCompositor::UpdateType));
  MOCK_METHOD3(EnableSubmission,
               void(const viz::SurfaceId&, media::VideoTransformation, bool));
};

class TestAudioSourceProviderClient : public WebAudioSourceProviderClient {
 public:
  // WebAudioSourceProviderClient:
  void SetFormat(uint32_t /*number_of_channels*/,
                 float /*sample_rate*/) override {
    is_format_set_ = true;
    format_run_loop_.Quit();
  }

  bool WaitForFormat() {
    format_run_loop_.Run();
    return is_format_set_;
  }

 private:
  bool is_format_set_ = false;
  base::RunLoop format_run_loop_;
};

class FixedSamplesRenderCallback
    : public media::AudioRendererSink::RenderCallback {
 public:
  explicit FixedSamplesRenderCallback(base::span<const float> samples)
      : samples_(samples) {}

  // media::AudioRendererSink::RenderCallback:
  int Render(base::TimeDelta /*delay*/,
             base::TimeTicks /*delay_timestamp*/,
             const media::AudioGlitchInfo& /*glitch_info*/,
             media::AudioBus* dest) override {
    const size_t dest_frames = static_cast<size_t>(dest->frames());
    EXPECT_EQ(dest->channels(), 1);
    EXPECT_GE(dest_frames, samples_.size());
    if (dest->channels() != 1 || dest_frames < samples_.size()) {
      return 0;
    }
    dest->channel(0).copy_prefix_from(base::span(samples_));
    return static_cast<int>(samples_.size());
  }

  void OnRenderError() override {}

 private:
  Vector<float> samples_;
};

constexpr auto kTestAudioSamples =
    std::to_array<float>({0.25f, -0.5f, 0.75f, -0.25f});

std::array<float, kTestAudioSamples.size()> ProvideAudioInput(
    WebAudioSourceProviderImpl* provider) {
  alignas(media::AudioBus::kChannelAlignment)
      std::array<float, kTestAudioSamples.size()>
          captured = {};
  auto output_spans = std::to_array<base::span<float>>({base::span(captured)});
  provider->ProvideInput(output_spans, kTestAudioSamples.size());
  return captured;
}

media::AudioParameters CreateTestAudioParameters() {
  return media::AudioParameters(media::AudioParameters::AUDIO_PCM_LINEAR,
                                media::ChannelLayoutConfig::Mono(), 48000,
                                kTestAudioSamples.size());
}

void ExpectAllZero(base::span<const float> samples) {
  for (float sample : samples) {
    EXPECT_EQ(sample, 0.0f);
  }
}

void ExpectSamplesEqual(base::span<const float> actual,
                        base::span<const float> expected) {
  ASSERT_EQ(actual.size(), expected.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    EXPECT_FLOAT_EQ(actual[i], expected[i]);
  }
}

}  // namespace

class WebMediaPlayerImplTest
    : public testing::Test,
      private WebTestingSupport::WebScopedMockScrollbars {
 public:
  WebMediaPlayerImplTest()
      : media_thread_("MediaThreadForTest"),
        context_provider_(viz::TestContextProvider::CreateGLES()),
        audio_parameters_(media::TestAudioParameters::Normal()),
        client_(MakeGarbageCollected<NiceMock<MockWebMediaPlayerClient>>()),
        memory_dump_manager_(
            base::trace_event::MemoryDumpManager::CreateInstanceForTesting()) {
    web_view_helper_.Initialize();
    media_thread_.StartAndWaitForTesting();
  }

  void InitializeSurfaceLayerBridge() {
    surface_layer_bridge_ =
        std::make_unique<NiceMock<MockSurfaceLayerBridge>>();
    surface_layer_bridge_ptr_ = surface_layer_bridge_.get();

    EXPECT_CALL(*client_, SetCcLayer(_)).Times(0);
    ON_CALL(*surface_layer_bridge_ptr_, GetSurfaceId())
        .WillByDefault(ReturnRef(surface_id_));
  }

  WebMediaPlayerImplTest(const WebMediaPlayerImplTest&) = delete;
  WebMediaPlayerImplTest& operator=(const WebMediaPlayerImplTest&) = delete;

  ~WebMediaPlayerImplTest() override {
    if (!wmpi_)
      return;
    EXPECT_CALL(*client_, SetCcLayer(nullptr));
    EXPECT_CALL(*client_, MediaRemotingStopped(_));

    // Destruct WebMediaPlayerImpl and pump the message loop to ensure that
    // objects passed to the message loop for destruction are released.
    //
    // NOTE: This should be done before any other member variables are
    // destructed since WMPI may reference them during destruction.
    wmpi_->Shutdown();
    wmpi_.reset();

    CycleThreads();
  }

 protected:
  void InitializeWebMediaPlayerImpl(
      std::unique_ptr<media::Demuxer> demuxer_override = nullptr,
      WebContentDecryptionModule* initial_cdm = nullptr) {
    // We want to avoid the "Uninteresting mock function call" warning.
    EXPECT_CALL(*this, IsShuttingDown())
        .Times(AnyNumber())
        .WillRepeatedly(Return(false));

    auto media_log = std::make_unique<NiceMock<media::MockMediaLog>>();
    InitializeSurfaceLayerBridge();

    // Retain a raw pointer to |media_log| for use by tests. Meanwhile, give its
    // ownership to |wmpi_|. Reject attempts to reinitialize to prevent orphaned
    // expectations on previous |media_log_|.
    ASSERT_FALSE(media_log_) << "Reinitialization of media_log_ is disallowed";
    media_log_ = media_log.get();

    auto factory_selector = std::make_unique<media::RendererFactorySelector>();
    renderer_factory_selector_ = factory_selector.get();
    decoder_factory_ = std::make_unique<media::DefaultDecoderFactory>(nullptr);
    media::MediaPlayerLoggingID player_id =
        media::GetNextMediaPlayerLoggingID();
#if BUILDFLAG(IS_ANDROID)
    factory_selector->AddBaseFactory(
        media::RendererType::kRendererImpl,
        std::make_unique<media::RendererImplFactory>(
            media_log.get(), decoder_factory_.get(),
            media::RendererImplFactory::GetGpuFactoriesCB(), player_id));
    factory_selector->StartRequestRemotePlayStateCB(base::DoNothing());
#else
    factory_selector->AddBaseFactory(
        media::RendererType::kRendererImpl,
        std::make_unique<media::RendererImplFactory>(
            media_log.get(), decoder_factory_.get(),
            media::RendererImplFactory::GetGpuFactoriesCB(), player_id,
            nullptr));
#endif

    mojo::Remote<media::mojom::blink::MediaMetricsProvider> provider;
    media::MediaMetricsProvider::Create(
        media::MediaMetricsProvider::BrowsingMode::kNormal,
        media::MediaMetricsProvider::FrameStatus::kNotTopFrame,
        ukm::kInvalidSourceId, media::VideoDecodePerfHistory::SaveCallback(),
        BindRepeating(&WebMediaPlayerImplTest::IsShuttingDown,
                      Unretained(this)),
        media::PictureInPictureEventsInfo::AutoPipReasonCallback(),
        CrossVariantMojoReceiver<
            media::mojom::MediaMetricsProviderInterfaceBase>(
            provider.BindNewPipeAndPassReceiver()));

    // Initialize provider since none of the tests below actually go through the
    // full loading/pipeline initialize phase. If this ever changes the provider
    // will start DCHECK failing.
    provider->Initialize(false, media::mojom::MediaURLScheme::kHttp,
                         media::mojom::MediaStreamType::kNone);

    audio_sink_ =
        base::MakeRefCounted<NiceMock<media::MockAudioRendererSink>>();

    url_index_ = std::make_unique<UrlIndex>(&mock_resource_fetch_context_,
                                            media_thread_.task_runner());

    auto compositor = std::make_unique<NiceMock<MockVideoFrameCompositor>>(
        media_thread_.task_runner());
    compositor_ = compositor.get();

    CHECK(!wmpi_);
    WebLocalFrame* frame = GetWebLocalFrame();
    wmpi_ = std::make_unique<WebMediaPlayerImpl>(
        frame->Scheduler(), frame->GetSecurityOrigin(),
        frame->GetDocument().Url(), frame->GetDocument().Title(),
        // Unretained() is safe because `wmpi_` is destroyed before
        // `web_view_helper_`, which owns the frame.
        BindRepeating(&WebLocalFrame::HasTransientUserActivation,
                      Unretained(frame)),
        client_.Get(), &encrypted_client_, &delegate_,
        std::move(factory_selector), url_index_.get(), std::move(compositor),
        std::move(media_log), player_id, WebMediaPlayerBuilder::DeferLoadCB(),
        audio_sink_, media_thread_.task_runner(), media_thread_.task_runner(),
        media_thread_.task_runner(), media_thread_.task_runner(), initial_cdm,
        media::RequestRoutingTokenCallback(), mock_observer_.AsWeakPtr(), false,
        provider.Unbind(),
        blink::BindOnce(&WebMediaPlayerImplTest::CreateMockSurfaceLayerBridge,
                        base::Unretained(this)),
        viz::TestContextProvider::CreateGLES(), is_background_suspend_enabled_,
        is_background_video_playback_enabled_, true,
        std::move(demuxer_override), nullptr);
  }

  std::unique_ptr<WebSurfaceLayerBridge> CreateMockSurfaceLayerBridge(
      WebSurfaceLayerBridgeObserver*,
      cc::UpdateSubmissionStateCB) {
    return std::move(surface_layer_bridge_);
  }

  WebLocalFrame* GetWebLocalFrame() {
    return web_view_helper_.LocalMainFrame();
  }

  void SetNetworkState(WebMediaPlayer::NetworkState state) {
    EXPECT_CALL(*client_, NetworkStateChanged());
    wmpi_->SetNetworkState(state);
  }

  void SetReadyState(WebMediaPlayer::ReadyState state) {
    EXPECT_CALL(*client_, ReadyStateChanged());
    wmpi_->SetReadyState(state);
  }

  void SetDuration(base::TimeDelta value) {
    wmpi_->SetPipelineMediaDurationForTest(value);
    wmpi_->OnDurationChange();
  }

  MOCK_METHOD(bool, IsShuttingDown, ());

  base::TimeDelta GetCurrentTimeInternal() {
    return wmpi_->GetCurrentTimeInternal();
  }

  void SetPaused(bool is_paused) { wmpi_->paused_ = is_paused; }
  void SetSeeking(bool is_seeking) { wmpi_->seeking_ = is_seeking; }
  void SetEnded(bool is_ended) { wmpi_->ended_ = is_ended; }
  void SetTickClock(const base::TickClock* clock) {
    wmpi_->SetTickClockForTest(clock);
  }
  void SetWasSuspendedForFrameClosed(bool is_suspended) {
    wmpi_->was_suspended_for_frame_closed_or_frozen_ = is_suspended;
  }

  bool IsPlaybackEventsRecorderBound() const {
    return wmpi_->playback_events_recorder_.is_bound();
  }

  bool IsPlaybackEventsRecorderTimerRunning() const {
    return wmpi_->playback_events_recorder_timer_.IsRunning();
  }

  mojo::PendingReceiver<media::mojom::blink::PlaybackEventsRecorder>
  BindPlaybackEventsRecorder() {
    wmpi_->playback_events_recorder_.reset();
    auto receiver =
        wmpi_->playback_events_recorder_.BindNewPipeAndPassReceiver();
    wmpi_->playback_events_recorder_.set_disconnect_handler(blink::BindOnce(
        &WebMediaPlayerImpl::OnPlaybackEventsRecorderDisconnected,
        base::Unretained(wmpi_.get())));
    return receiver;
  }

#if BUILDFLAG(ENABLE_HLS_DEMUXER)
  scoped_refptr<UrlData> GetUrlDataForCorsMode(
      WebMediaPlayer::CorsMode player_cors_mode,
      const GURL& url,
      media::DataSource::CorsMode request_cors_mode,
      media::DataSource::FrameOriginPolicy frame_origin_policy =
          media::DataSource::FrameOriginPolicy::kAllow) {
    wmpi_->cors_mode_ = player_cors_mode;
    scoped_refptr<UrlData> result;
    wmpi_->GetUrlData(
        url, media::DataSource::CacheMode::kBypassCache,
        media::DataSource::EncodingMode::kIdentity, request_cors_mode,
        frame_origin_policy,
        blink::BindOnce(
            [](scoped_refptr<UrlData>* out, scoped_refptr<UrlData> data) {
              *out = std::move(data);
            },
            blink::Unretained(&result)));
    return result;
  }
#endif

  void SetFullscreen(bool is_fullscreen) {
    wmpi_->overlay_enabled_ = is_fullscreen;
    wmpi_->overlay_info_.is_fullscreen = is_fullscreen;
  }

  void SetMetadata(bool has_audio, bool has_video) {
    wmpi_->SetNetworkState(WebMediaPlayer::kNetworkStateLoaded);

    EXPECT_CALL(*client_, ReadyStateChanged());
    wmpi_->SetReadyState(WebMediaPlayer::kReadyStateHaveMetadata);
    wmpi_->pipeline_metadata_.has_audio = has_audio;
    wmpi_->pipeline_metadata_.has_video = has_video;

    if (has_video) {
      wmpi_->pipeline_metadata_.video_decoder_config =
          TestVideoConfig::Normal();
    }

    if (has_audio) {
      wmpi_->pipeline_metadata_.audio_decoder_config =
          TestAudioConfig::Normal();
    }
  }

  void SetError(media::PipelineStatus status = media::PIPELINE_ERROR_DECODE) {
    wmpi_->OnError(status);
  }

  void OnMetadata(const media::PipelineMetadata& metadata) {
    wmpi_->OnMetadata(metadata);
  }

  void OnWaiting(media::WaitingReason reason) { wmpi_->OnWaiting(reason); }

  void OnVideoNaturalSizeChange(const gfx::Size& size) {
    wmpi_->OnVideoNaturalSizeChange(size);
  }

  void OnVideoConfigChange(const media::VideoDecoderConfig& config) {
    wmpi_->OnVideoConfigChange(config);
  }

  WebMediaPlayerImpl::PlayState ComputePlayState() {
    return wmpi_->UpdatePlayState_ComputePlayState(false, true, false, false,
                                                   false);
  }

  WebMediaPlayerImpl::PlayState ComputePlayState_FrameHidden() {
    return wmpi_->UpdatePlayState_ComputePlayState(false, true, false, true,
                                                   false);
  }

  WebMediaPlayerImpl::PlayState ComputePlayState_Suspended() {
    return wmpi_->UpdatePlayState_ComputePlayState(false, true, true, false,
                                                   false);
  }

  WebMediaPlayerImpl::PlayState ComputePlayState_Flinging() {
    return wmpi_->UpdatePlayState_ComputePlayState(true, true, false, false,
                                                   false);
  }

  WebMediaPlayerImpl::PlayState ComputePlayState_BackgroundedStreaming() {
    return wmpi_->UpdatePlayState_ComputePlayState(false, false, false, true,
                                                   false);
  }

  WebMediaPlayerImpl::PlayState ComputePlayState_FrameHiddenPictureInPicture() {
    return wmpi_->UpdatePlayState_ComputePlayState(false, true, false, true,
                                                   true);
  }

  bool IsSuspended() { return wmpi_->pipeline_controller_->IsSuspended(); }

  bool IsStreaming() const { return wmpi_->IsStreaming(); }

  int64_t GetDataSourceMemoryUsage() const {
    return wmpi_->demuxer_manager_->GetDataSourceMemoryUsage();
  }

  void AddBufferedRanges() {
    wmpi_->buffered_data_source_host_->AddBufferedByteRange(0, 1);
  }

  void SetDelegateState(WebMediaPlayerImpl::DelegateState state) {
    wmpi_->SetDelegateState(state, false);
  }

  void SetOriginTainted() { wmpi_->is_origin_tainted_ = true; }

  void SetUpMediaSuspend(bool enable) {
    is_background_suspend_enabled_ = enable;
  }

  void SetUpBackgroundVideoPlayback(bool enable) {
    is_background_video_playback_enabled_ = enable;
  }

  bool IsBackgroundVideoPlaybackAllowed() const {
    return wmpi_->allow_background_video_playback_;
  }

  bool IsPausedBecausePageHidden() const {
    return wmpi_->IsPausedBecausePageHidden();
  }

  bool IsPausedBecauseFrameHidden() const {
    return wmpi_->IsPausedBecauseFrameHidden();
  }

  void HidePlayerPage() {
    base::RunLoop loop;
    EXPECT_CALL(*compositor_, SetIsPageVisible(false))
        .WillOnce(RunClosure(loop.QuitClosure()));

    delegate_.SetPageHiddenForTesting(true);
    SetWasSuspendedForFrameClosed(false);

    wmpi_->OnPageHidden();

    loop.Run();

    // Clear the mock so it doesn't have a stale QuitClosure.
    testing::Mock::VerifyAndClearExpectations(compositor_);
  }

  void ShowPlayerPage() {
    base::RunLoop loop;
    EXPECT_CALL(*compositor_, SetIsPageVisible(true))
        .WillOnce(RunClosure(loop.QuitClosure()));

    delegate_.SetPageHiddenForTesting(false);
    SetWasSuspendedForFrameClosed(false);

    wmpi_->OnPageShown();

    loop.Run();

    // Clear the mock so it doesn't have a stale QuitClosure.
    testing::Mock::VerifyAndClearExpectations(compositor_);
  }

  void HidePlayerFrame() {
    SetWasSuspendedForFrameClosed(false);
    wmpi_->OnFrameHidden();
  }

  void ShowPlayerFrame() {
    SetWasSuspendedForFrameClosed(false);
    wmpi_->OnFrameShown();
  }

  void BackgroundPlayer(BackgroundBehaviorType type) {
    switch (type) {
      case BackgroundBehaviorType::Page:
        HidePlayerPage();
        return;
      case BackgroundBehaviorType::Frame:
        HidePlayerFrame();
        return;
    }

    NOTREACHED();
  }

  void ForegroundPlayer(BackgroundBehaviorType type) {
    switch (type) {
      case BackgroundBehaviorType::Page:
        ShowPlayerPage();
        return;
      case BackgroundBehaviorType::Frame:
        ShowPlayerFrame();
        return;
    }

    NOTREACHED();
  }

  void Play() { wmpi_->Play(); }

  void Pause(WebMediaPlayer::PauseReason pause_reason) {
    wmpi_->Pause(pause_reason);
  }

  void SetSuspendState(bool is_suspended) {
    wmpi_->SetSuspendState(is_suspended);
  }

  void SetLoadType(WebMediaPlayer::LoadType load_type) {
    wmpi_->load_type_ = load_type;
  }

  bool IsVideoTrackDisabled() const { return wmpi_->video_track_disabled_; }

  bool IsDisableVideoTrackPending() const {
    return !wmpi_->is_background_status_change_cancelled_;
  }

  gfx::Size GetNaturalSize() const {
    return wmpi_->pipeline_metadata_.natural_size;
  }

  VideoDecodeStatsReporter* GetVideoStatsReporter() const {
    return wmpi_->video_decode_stats_reporter_.get();
  }

  media::VideoCodecProfile GetVideoStatsReporterCodecProfile() const {
    DCHECK(GetVideoStatsReporter());
    return GetVideoStatsReporter()->codec_profile_;
  }

  bool ShouldCancelUponDefer() const {
    auto* ds = wmpi_->demuxer_manager_->GetDataSourceForTesting();
    CHECK_NE(ds, nullptr);
    // TODO(crbug.com/40243452): Can we add |cancel_on_defer_for_testing| to
    // CrossOriginDataSource? We can't do a |GetAsMultiBufferDataSource| since
    // MBDS is in blink, and we can't import that into media.
    return static_cast<const MultiBufferDataSource*>(ds)
        ->cancel_on_defer_for_testing();
  }

  bool IsDataSourceMarkedAsPlaying() const {
    auto* ds = wmpi_->demuxer_manager_->GetDataSourceForTesting();
    CHECK_NE(ds, nullptr);
    // See comment in |ShouldCancelUponDefer|.
    return static_cast<const MultiBufferDataSource*>(ds)->media_has_played();
  }

  scoped_refptr<media::VideoFrame> CreateFrame() {
    gfx::Size size(8, 8);
    return media::VideoFrame::CreateFrame(media::PIXEL_FORMAT_I420, size,
                                          gfx::Rect(size), size,
                                          base::TimeDelta());
  }

  void RequestVideoFrameCallback() { wmpi_->RequestVideoFrameCallback(); }
  void GetVideoFramePresentationMetadata() {
    wmpi_->GetVideoFramePresentationMetadata();
  }
  void UpdateFrameIfStale() { wmpi_->UpdateFrameIfStale(); }

  void OnNewFramePresentedCallback() { wmpi_->OnNewFramePresentedCallback(); }

  scoped_refptr<media::VideoFrame> GetCurrentFrameFromCompositor() {
    return wmpi_->GetCurrentFrameFromCompositor();
  }

  enum class LoadType { kFullyBuffered, kStreaming, kPartiallyBuffered };
  void Load(std::string data_file,
            LoadType load_type = LoadType::kFullyBuffered) {
    const bool is_fully_buffered = load_type == LoadType::kFullyBuffered;
    const bool is_streaming = load_type == LoadType::kStreaming;

    // The URL is used by MultiBufferDataSource to determine if it should assume
    // the resource is fully buffered locally. We can use a fake one here since
    // we're injecting the response artificially. It's value is unknown to the
    // underlying demuxer.
    const KURL kTestURL(
        String::FromUtf8(std::string(is_fully_buffered ? "file" : "http") +
                         "://example.com/sample.webm"));

    // This block sets up a fetch context which ultimately provides us a pointer
    // to the WebAssociatedURLLoaderClient handed out by the DataSource after it
    // requests loading of a resource. We then use that client as if we are the
    // network stack and "serve" an in memory file to the DataSource.
    const bool should_have_client =
        !wmpi_->demuxer_manager_->HasDemuxerOverride();
    WebAssociatedURLLoaderClient* client = nullptr;
    if (should_have_client) {
      EXPECT_CALL(mock_resource_fetch_context_, CreateUrlLoader(_))
          .WillRepeatedly(
              [&client](const WebAssociatedURLLoaderOptions&) {
                auto a =
                    std::make_unique<NiceMock<MockWebAssociatedURLLoader>>();
                EXPECT_CALL(*a, LoadAsynchronously(_, _))
                    .WillRepeatedly(testing::SaveArg<1>(&client));
                return a;
              });
    }

    wmpi_->Load(WebMediaPlayer::kLoadTypeURL,
                WebMediaPlayerSource(WebURL(kTestURL)),
                WebMediaPlayer::kCorsModeUnspecified,
                /*is_cache_disabled=*/false);

    base::RunLoop().RunUntilIdle();
    if (!should_have_client) {
      return;
    }
    EXPECT_TRUE(client);

    // Load a real media file into memory.
    scoped_refptr<media::DecoderBuffer> data =
        media::ReadTestDataFile(data_file);

    // "Serve" the file to the DataSource. Note: We respond with 200 okay, which
    // will prevent range requests or partial responses from being used. For
    // streaming responses, we'll pretend we don't know the content length.
    const int64_t content_length =
        is_streaming ? -1 : static_cast<int64_t>(data->size());
    WebURLResponse response(kTestURL);
    if (load_type == LoadType::kPartiallyBuffered) {
      response.SetHttpHeaderField(WebString("Accept-Ranges"),
                                  WebString("bytes"));
    }
    response.SetHttpHeaderField(
        WebString("Content-Length"),
        WebString::FromUtf8(base::NumberToString(content_length)));
    response.SetExpectedContentLength(content_length);
    response.SetHttpStatusCode(200);
    client->DidReceiveResponse(response);

    // Copy over the file data. For partially buffered loads, withhold the last
    // byte so BufferedDataSourceHostImpl sees unloaded bytes remaining.
    auto data_span = base::span(*data);
    if (load_type == LoadType::kPartiallyBuffered) {
      data_span = data_span.first(data_span.size() - 1);
    }
    client->DidReceiveData(base::as_chars(data_span));

    // If we're pretending to be a streaming or partially buffered resource,
    // don't complete the load.
    if (is_fully_buffered) {
      client->DidFinishLoading();
    }
  }

  // This runs until we reach the |ready_state_|. Attempting to wait for ready
  // states < kReadyStateHaveCurrentData in non-startup-suspend test cases is
  // unreliable due to asynchronous execution of tasks on the
  // base::test:TaskEnvironment.
  void LoadAndWaitForReadyState(std::string data_file,
                                WebMediaPlayer::ReadyState ready_state,
                                LoadType load_type = LoadType::kFullyBuffered) {
    Load(data_file, load_type);
    while (wmpi_->GetReadyState() < ready_state) {
      base::RunLoop loop;
      EXPECT_CALL(*client_, ReadyStateChanged())
          .WillRepeatedly(RunClosure(loop.QuitClosure()));
      loop.Run();

      // Clear the mock so it doesn't have a stale QuitClosure.
      testing::Mock::VerifyAndClearExpectations(client_.Get());
    }

    // Verify we made it through pipeline startup.
    EXPECT_TRUE(wmpi_->demuxer_manager_->HasDataSource());
    EXPECT_TRUE(wmpi_->demuxer_manager_->HasDemuxer());

    if (ready_state > WebMediaPlayer::kReadyStateHaveCurrentData)
      EXPECT_FALSE(wmpi_->seeking_);
  }

  void LoadAndWaitForCurrentData(std::string data_file) {
    LoadAndWaitForReadyState(data_file,
                             WebMediaPlayer::kReadyStateHaveCurrentData);
  }

  void WaitForReadyStateHaveCurrentData() {
    // This runs until we reach the have current data state. Attempting to wait
    // for states < kReadyStateHaveCurrentData is unreliable due to asynchronous
    // execution of tasks on the base::test:TaskEnvironment.
    while (wmpi_->GetReadyState() <
           WebMediaPlayer::kReadyStateHaveCurrentData) {
      base::RunLoop loop;
      EXPECT_CALL(*client_, ReadyStateChanged())
          .WillRepeatedly(RunClosure(loop.QuitClosure()));
      loop.Run();

      // Clear the mock so it doesn't have a stale QuitClosure.
      testing::Mock::VerifyAndClearExpectations(client_.Get());
    }
  }

  void CycleThreads() {
    // Ensure any tasks waiting to be posted to the media thread are posted.
    base::RunLoop().RunUntilIdle();

    // Flush all media tasks.
    media_thread_.FlushForTesting();

    // Cycle anything that was posted back from the media thread.
    base::RunLoop().RunUntilIdle();
  }

  void OnProgress() { wmpi_->OnProgress(); }

  bool HasPendingSuspendResumeCycle() const {
    return wmpi_->pending_suspend_resume_cycle_;
  }

  bool AttemptingSuspendedStart() const {
    return wmpi_->attempting_suspended_start_;
  }

  void OnFirstFrame() {
    wmpi_->OnFirstFrame(base::TimeTicks::Now(), /*is_frame_readable=*/true);
  }

  void OnRendererSwitchRequired() { wmpi_->OnRendererSwitchRequired(); }

  media::RendererType GetRendererType() const { return wmpi_->renderer_type_; }

  bool HasCdmContextRef() const { return !!wmpi_->cdm_context_ref_; }

  void NotifyDownloading(bool is_downloading) {
    wmpi_->NotifyDownloading(is_downloading);
  }

  void CreateCdm() {
    media::CdmConfig cdm_config = {media::kClearKeyKeySystem, false, false,
                                   false};

    if (!key_systems_) {
      key_systems_ = std::make_unique<media::KeySystemsImpl>();
    }
    web_cdm_ = WebContentDecryptionModuleImpl::CreateForTesting(
        mock_cdm_, cdm_config, key_systems_.get());
  }

  void SetCdm() {
    DCHECK(web_cdm_);
    EXPECT_CALL(*mock_cdm_, GetCdmContext())
        .WillRepeatedly(Return(&mock_cdm_context_));
    wmpi_->SetCdmInternal(web_cdm_.get());
  }

  media::MemoryDumpProviderProxy* GetMainThreadMemDumper() {
    return wmpi_->main_thread_mem_dumper_.get();
  }
  media::MemoryDumpProviderProxy* GetMediaThreadMemDumper() {
    return wmpi_->media_thread_mem_dumper_.get();
  }

  test::TaskEnvironment task_environment_;

  // "Media" thread. This is necessary because WMPI destruction waits on a
  // WaitableEvent.
  base::Thread media_thread_;

  // Blink state.
  frame_test_helpers::WebViewHelper web_view_helper_;

  scoped_refptr<viz::TestContextProvider> context_provider_;
  raw_ptr<NiceMock<MockVideoFrameCompositor>, DanglingUntriaged> compositor_;

  scoped_refptr<NiceMock<media::MockAudioRendererSink>> audio_sink_;
  MockResourceFetchContext mock_resource_fetch_context_;
  std::unique_ptr<UrlIndex> url_index_;

  // Audio hardware configuration.
  media::AudioParameters audio_parameters_;

  bool is_background_suspend_enabled_ = false;
  bool is_background_video_playback_enabled_ = true;

  // The client interface used by |wmpi_|.
  Persistent<NiceMock<MockWebMediaPlayerClient>> client_;
  MockWebMediaPlayerEncryptedMediaClient encrypted_client_;

  std::unique_ptr<media::KeySystemsImpl> key_systems_;

  // Used to create the media::MockCdm to test encrypted playback.
  scoped_refptr<media::MockCdm> mock_cdm_ =
      base::MakeRefCounted<media::MockCdm>();
  std::unique_ptr<WebContentDecryptionModule> web_cdm_;
  media::MockCdmContext mock_cdm_context_;

  viz::FrameSinkId frame_sink_id_ = viz::FrameSinkId(1, 1);
  viz::LocalSurfaceId local_surface_id_ = viz::LocalSurfaceId(
      11,
      base::UnguessableToken::CreateForTesting(0x111111, 0));
  viz::SurfaceId surface_id_ =
      viz::SurfaceId(frame_sink_id_, local_surface_id_);

  NiceMock<MockWebMediaPlayerDelegate> delegate_;

  // Use NiceMock since most tests do not care about this.
  std::unique_ptr<NiceMock<MockSurfaceLayerBridge>> surface_layer_bridge_;
  raw_ptr<NiceMock<MockSurfaceLayerBridge>, DanglingUntriaged>
      surface_layer_bridge_ptr_ = nullptr;

  // Only valid once set by InitializeWebMediaPlayerImpl(), this is for
  // verifying a subset of potential media logs.
  raw_ptr<NiceMock<media::MockMediaLog>, DanglingUntriaged> media_log_ =
      nullptr;

  // Raw pointer of the media::RendererFactorySelector owned by |wmpi_|.
  raw_ptr<media::RendererFactorySelector, DanglingUntriaged>
      renderer_factory_selector_ = nullptr;

  // default decoder factory for WMPI
  std::unique_ptr<media::DecoderFactory> decoder_factory_;

  // The WebMediaPlayerImpl's media observer.
  NiceMock<MockMediaObserver> mock_observer_;

  base::SimpleTestTickClock tick_clock_;

  // The WebMediaPlayerImpl instance under test.
  std::unique_ptr<WebMediaPlayerImpl> wmpi_;

  std::unique_ptr<base::trace_event::MemoryDumpManager> memory_dump_manager_;
};

TEST_F(WebMediaPlayerImplTest, ConstructAndDestroy) {
  InitializeWebMediaPlayerImpl();
  EXPECT_FALSE(IsSuspended());
}

TEST_F(WebMediaPlayerImplTest, UnlockBackgroundPlayback) {
  InitializeWebMediaPlayerImpl();

  // Page hidden should lock background video playback.
  delegate_.SetPageHiddenForTesting(true);
  wmpi_->OnPageHidden();
  EXPECT_FALSE(IsBackgroundVideoPlaybackAllowed());

  // UnlockBackgroundPlayback should unlock background video playback without
  // user activation.
  wmpi_->UnlockBackgroundPlayback();
  EXPECT_TRUE(IsBackgroundVideoPlaybackAllowed());
}

// Verify LoadAndWaitForCurrentData() functions without issue.
TEST_F(WebMediaPlayerImplTest, LoadAndDestroy) {
  InitializeWebMediaPlayerImpl();
  EXPECT_FALSE(IsSuspended());
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);
  LoadAndWaitForCurrentData(kAudioOnlyTestFile);
  EXPECT_FALSE(IsSuspended());
  CycleThreads();

  // The data source contains the entire file, so subtract it from the memory
  // usage to ensure we're getting audio buffer and demuxer usage too.
  const int64_t data_source_size = GetDataSourceMemoryUsage();
  EXPECT_GT(data_source_size, 0);
  EXPECT_GT(V8ExternalMemoryAccounterBase::
                GetTotalAmountOfExternalAllocatedMemoryForTesting(
                    task_environment_.isolate()),
            data_source_size);
}

// Verify LoadAndWaitForCurrentData() functions without issue.
TEST_F(WebMediaPlayerImplTest, LoadAndDestroyDataUrl) {
  InitializeWebMediaPlayerImpl();
  EXPECT_FALSE(IsSuspended());
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  const KURL kMp3DataUrl(
      "data://audio/mp3;base64,SUQzAwAAAAAAFlRFTkMAAAAMAAAAQW1hZGV1cyBQcm//"
      "+5DEAAAAAAAAAAAAAAAAAAAAAABYaW5nAAAADwAAAAwAAAftABwcHBwcHBwcMTExMTExMTFG"
      "RkZGRkZGRlpaWlpaWlpaWm9vb29vb29vhISEhISEhISYmJiYmJiYmJitra2tra2trcLCwsLC"
      "wsLC3t7e3t7e3t7e7+/v7+/v7+///////////"
      "wAAADxMQU1FMy45OHIErwAAAAAudQAANCAkCK9BAAHMAAAHbZV/"
      "jdYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAD/"
      "+0DEAAABcAOH1AAAIhcbaLc80EgAAAAAAPAAAP/"
      "0QfAAQdBwGBwf8AwGAgAAMBYxgxBgaTANj4NBIJgwVX+"
      "jXKCAMFgC8LgBGBmB3KTAhAT8wIQFjATAWhyLf4TUFdHcW4WkdwwxdMT3EaJEeo4UknR8dww"
      "wlxIj1RZJJ98S0khhhhiaPX/8LqO4YYS4kRhRhf/8nD2HsYj1HqZF4vf9YKiIKgqIlQAMA3/"
      "kQAMHsToyV0cDdv/"
      "7IMQHgEgUaSld4QAg1A0lde4cXDskP7w0MysiKzEUARMCEBQwLQPAwC8VADBwCsOwF+v///"
      "6ydVW3tR1HNzg22xv+3Z9gAAOgA//"
      "pg1gxGG0G6aJdDp5LCgnFycZmDJi0ADQhRrZGzKGQAqP//3t3Xe3pUv19yF6v7FIAAiMAb/"
      "3/"
      "+yDEAwBGpBsprn9gIN0NZOn9lFyAAGa1QaI6ZhLqtGY3QFgnJ4BlymYWTBYNQ4LcX88rfX/"
      "1Yu+8WKLoSm09u7Fd1QADgbfwwBECUMBpB+TDDGAUySsMLO80jP18xowMNGTBgotYkm3gPv/"
      "/6P1v2pspRShZJjXgT7V1AAAoAG/9//"
      "sgxAMCxzRpKa9k5KDODOUR7ihciAAsEwYdoVZqATrn1uJSYowIBg9gKn0MboJlBF3Fh4YAfX"
      "//9+52v6qhZt7o244rX/JfRoADB+B5MPsQ401sRj4pGKOeGUzuJDGwHEhUhAvBuMNAM1b//"
      "t9kSl70NlDrbJecU/t99aoAACMAD//7IMQCggY0Gymuf2Ag7A0k9f2UXPwAAGaFSZ/"
      "7BhFSu4Yy2FjHCYZlKoYQTiEMTLaGxV5nNu/8UddjmtWbl6r/SYAN/pAADACAI8wHQHwMM/"
      "XrDJuAv48nRNEXDHS8w4YMJCy0aSDbgm3//26S0noiIgkPfZn1Sa9V16dNAAAgAA//"
      "+yDEAoBHCGkpr2SkoMgDZXW/cAT4iAA8FEYeASxqGx/H20IYYpYHJg+AHH2GbgBlgl/"
      "1yQ2AFP///YpK32okeasc/f/+xXsAAJ1AA/"
      "9Ntaj1Pc0K7Yzw6FrOHlozEHzFYEEg6NANZbIn9a8p//j7HC6VvlmStt3o+pUAACMADfyA//"
      "sgxAOCRkwbKa5/YCDUDWU1/ZxcAGZVQZ27Zg/KweYuMFmm74hkSqYKUCINS0ZoxZ5XOv/"
      "8X7EgE4lCZDu7fc4AN/6BQHQwG0GpMMAUczI/wpM7iuM9TTGCQwsRMEBi8Cl7yAnv//"
      "2+belL59SGkk1ENqvyagAAKAAP/aAAEBGmGv/"
      "7IMQGAobYaSuvcOLgzA1lNe4cXGDeaOzj56RhnnIBMZrA4GMAKF4GBCJjK4gC+v///"
      "uh3b1WWRQNv2e/syS7ABAADCACBMPUSw0sNqj23G4OZHMzmKjGgLDBMkAzxpMNAE1b///"
      "od72VdCOtlpw1/764AAhwAf/0AAGUkeZb0Bgz/"
      "+yDEB4CGMBsrrn9gINgNJXX9qFxCcAYkOE7GsVJi6QBCEZCEEav2owqE3f4+KbGKLWKN29/"
      "YsAAC0AUAARAL5gMgLQYWGjRGQkBGh1MmZseGKjpgwUYCBoprUgcDlG//7372tX0y/"
      "zl33dN2ugIf/yIADoERhDlqm9CtAfsRzhlK//"
      "tAxAoAB7RpKPXhACHRkia3PPAAEkGL4EUFgCTA3BTMDkAcEgMgoCeefz/////"
      "oxOy73ryRx97nI2//YryIAhX0mveu/"
      "3tEgAAAABh2nnnBAAOYOK6ZtxB4mEYkiaDwX5gzgHGAkAUYGwB0kMGQFaKGBEAwDgHAUAcvP"
      "KwDfJeHEGqcMk3iN5blKocU8c6FA4FxhTqXf/OtXzv37ErkOYWXP/"
      "93kTV91+YNo3Lh8ECwliUABv7/"
      "+xDEAYPIREMrXcMAKAAAP8AAAARfwAADHinN1RU5NKTjkHN1Mc08dTJQjL4GBwgYEAK/"
      "X2a8/1qZjMtcFCUTiSXmteUeFNBWIqEKCioLiKyO10VVTEFNRTMuOTguMlVVVVVVVVVVVf/"
      "7EMQJg8AAAaQAAAAgAAA0gAAABFVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVV"
      "VVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVEFHAAA"
      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
      "AAAAAAAAAAAAAAAAAAP8=");

  wmpi_->Load(WebMediaPlayer::kLoadTypeURL,
              WebMediaPlayerSource(WebURL(kMp3DataUrl)),
              WebMediaPlayer::kCorsModeUnspecified,
              /*is_cache_disabled=*/false);

  base::RunLoop().RunUntilIdle();

  // Wait until we reach the have current data state.
  WaitForReadyStateHaveCurrentData();

  EXPECT_FALSE(IsSuspended());
  CycleThreads();
}

// Verify that preload=metadata suspend works properly.
TEST_F(WebMediaPlayerImplTest, LoadPreloadMetadataSuspend) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);
  LoadAndWaitForReadyState(kAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveMetadata);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  CycleThreads();
  EXPECT_TRUE(IsSuspended());
  EXPECT_TRUE(ShouldCancelUponDefer());

  // Wait until we reach the have current data state.
  WaitForReadyStateHaveCurrentData();
  // `OnPipelineSuspended()` posts demuxer memory reporting to `media_thread_`
  // and back to the main thread to update V8 external memory accounting, while
  // `WaitForReadyStateHaveCurrentData()` returns immediately if the ready state
  // was already reached during the earlier `CycleThreads()` call.
  CycleThreads();

  // The data source contains the entire file, so subtract it from the memory
  // usage to ensure there's no other memory usage.
  const int64_t data_source_size = GetDataSourceMemoryUsage();
  EXPECT_GT(data_source_size, 0);
  EXPECT_EQ(V8ExternalMemoryAccounterBase::
                GetTotalAmountOfExternalAllocatedMemoryForTesting(
                    task_environment_.isolate()),
            data_source_size);
}

// Verify that re-entrant Shutdown() during OnPipelineSuspended() does not
// destroy `pipeline_controller_` while it is still on the call stack.
TEST_F(WebMediaPlayerImplTest, ShutdownDuringOnPipelineSuspended) {
  InitializeWebMediaPlayerImpl();
  base::RunLoop loop;
  EXPECT_CALL(*client_, CouldPlayIfEnoughData())
      .WillOnce(Return(false))
      .WillOnce([&]() {
        EXPECT_CALL(*client_, SetCcLayer(nullptr));
        EXPECT_CALL(*client_, MediaRemotingStopped(_));
        wmpi_->Shutdown();
        loop.Quit();
        return true;
      });
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);
  Load(kAudioOnlyTestFile);
  loop.Run();

  wmpi_.reset();
  CycleThreads();
}

// Verify that Play() before kReadyStateHaveEnough doesn't increase buffer size.
TEST_F(WebMediaPlayerImplTest, NoBufferSizeIncreaseUntilHaveEnough) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(true));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);
  LoadAndWaitForReadyState(kAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveMetadata);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  wmpi_->Play();
  EXPECT_FALSE(IsDataSourceMarkedAsPlaying());

  while (wmpi_->GetReadyState() < WebMediaPlayer::kReadyStateHaveEnoughData) {
    // Clear the mock so it doesn't have a stale QuitClosure.
    testing::Mock::VerifyAndClearExpectations(client_.Get());

    base::RunLoop loop;
    EXPECT_CALL(*client_, ReadyStateChanged())
        .WillRepeatedly(RunClosure(loop.QuitClosure()));
    loop.Run();
  }

  EXPECT_TRUE(IsDataSourceMarkedAsPlaying());
}

// Verify that playing at kReadyStateHaveFutureData after preload=metadata
// suspend updates the data source playback state when kReadyStateHaveEnoughData
// is later reached via NotifyDownloading(false).
TEST_F(WebMediaPlayerImplTest,
       PlayAtHaveFutureDataAfterPreloadMetadataSuspend) {
  InitializeWebMediaPlayerImpl();
  SetTickClock(&tick_clock_);
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);

  // This test needs a file which is larger than the MultiBuffer block size;
  // otherwise we'll never complete initialization of the MultiBufferDataSource
  // when DidFinishLoading() is not called.
  constexpr char kLargeAudioOnlyTestFile[] = "bear_192kHz.wav";
  LoadAndWaitForReadyState(kLargeAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveMetadata,
                           LoadType::kPartiallyBuffered);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  NotifyDownloading(true);
  CycleThreads();
  EXPECT_TRUE(IsSuspended());
  EXPECT_TRUE(ShouldCancelUponDefer());
  EXPECT_EQ(wmpi_->GetReadyState(), WebMediaPlayer::kReadyStateHaveFutureData);

  // Simulate starting playback on `canplay` while CanPlayThrough() is still
  // false.
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(true));
  wmpi_->SetRate(1.0);
  wmpi_->Play();
  CycleThreads();
  EXPECT_FALSE(IsSuspended());
  EXPECT_EQ(wmpi_->GetReadyState(), WebMediaPlayer::kReadyStateHaveFutureData);
  EXPECT_FALSE(IsDataSourceMarkedAsPlaying());
  EXPECT_TRUE(ShouldCancelUponDefer());

  // When downloading pauses/completes and advances ReadyState to
  // kReadyStateHaveEnoughData, the data source must be notified of playback and
  // exit cancel-on-defer mode.
  NotifyDownloading(false);
  EXPECT_EQ(wmpi_->GetReadyState(), WebMediaPlayer::kReadyStateHaveEnoughData);
  EXPECT_TRUE(IsDataSourceMarkedAsPlaying());
  EXPECT_FALSE(ShouldCancelUponDefer());
}

// Verify that preload=metadata suspend works properly for streaming sources.
TEST_F(WebMediaPlayerImplTest, LoadPreloadMetadataSuspendNoStreaming) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);

  // This test needs a file which is larger than the MultiBuffer block size;
  // otherwise we'll never complete initialization of the MultiBufferDataSource.
  constexpr char kLargeAudioOnlyTestFile[] = "bear_192kHz.wav";
  Load(kLargeAudioOnlyTestFile, LoadType::kStreaming);

  // This runs until we reach the metadata state.
  while (wmpi_->GetReadyState() < WebMediaPlayer::kReadyStateHaveMetadata) {
    base::RunLoop loop;
    EXPECT_CALL(*client_, ReadyStateChanged())
        .WillRepeatedly(RunClosure(loop.QuitClosure()));
    loop.Run();

    // Clear the mock so it doesn't have a stale QuitClosure.
    testing::Mock::VerifyAndClearExpectations(client_.Get());
  }

  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  CycleThreads();
  EXPECT_FALSE(IsSuspended());
}

// Verify that lazy load for preload=metadata works properly.
TEST_F(WebMediaPlayerImplTest, LazyLoadPreloadMetadataSuspend) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);

  // Don't set poster, but ensure we still reach suspended state.

  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveMetadata);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  CycleThreads();
  EXPECT_TRUE(IsSuspended());
  EXPECT_TRUE(wmpi_->DidLazyLoad());
  EXPECT_FALSE(ShouldCancelUponDefer());

  // Wait until we reach the have current data state.
  WaitForReadyStateHaveCurrentData();
  // `OnPipelineSuspended()` posts demuxer memory reporting to `media_thread_`
  // and back to the main thread to update V8 external memory accounting, while
  // `WaitForReadyStateHaveCurrentData()` returns immediately if the ready state
  // was already reached during the earlier `CycleThreads()` call.
  CycleThreads();

  // The data source contains the entire file, so subtract it from the memory
  // usage to ensure there's no other memory usage.
  const int64_t data_source_size = GetDataSourceMemoryUsage();
  EXPECT_GT(data_source_size, 0);
  EXPECT_EQ(V8ExternalMemoryAccounterBase::
                GetTotalAmountOfExternalAllocatedMemoryForTesting(
                    task_environment_.isolate()),
            data_source_size);

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

// Verify that shutting down WebMediaPlayerImpl before destroying it cancels the
// delayed lazy load StopPreloading callback before DemuxerManager is destroyed.
TEST_F(WebMediaPlayerImplTest,
       LazyLoadPreloadMetadataSuspendShutdownBeforeDestroy) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);

  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveMetadata);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  CycleThreads();
  EXPECT_TRUE(IsSuspended());
  EXPECT_TRUE(wmpi_->DidLazyLoad());
  EXPECT_FALSE(ShouldCancelUponDefer());

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
  EXPECT_CALL(*client_, SetCcLayer(nullptr));
  EXPECT_CALL(*client_, MediaRemotingStopped(_));

  // Shut down the player without destroying it yet, then cycle threads so
  // DestructionHelper deletes `demuxer_manager_`.
  wmpi_->Shutdown();
  CycleThreads();

  // Wait past the 250ms delay used by `have_enough_after_lazy_load_cb_` while
  // `wmpi_` is still alive.
  base::RunLoop loop;
  GetWebLocalFrame()
      ->Scheduler()
      ->GetTaskRunner(TaskType::kMediaElementEvent)
      ->PostDelayedTask(FROM_HERE, loop.QuitClosure(), base::Milliseconds(300));
  loop.Run();

  wmpi_.reset();
  CycleThreads();
}

// Verify that lazy load is skipped when rVFC has been requested.
TEST_F(WebMediaPlayerImplTest, LazyLoadSkippedForRVFC) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);

  EXPECT_CALL(*compositor_, SetOnFramePresentedCallback(_));
  RequestVideoFrameCallback();

  // Ensure we don't reach the suspended state.
  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveMetadata);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  CycleThreads();
  EXPECT_FALSE(IsSuspended());
  EXPECT_FALSE(wmpi_->DidLazyLoad());
}

// Verify that preload=metadata suspend video w/ poster uses zero video memory.
TEST_F(WebMediaPlayerImplTest, LoadPreloadMetadataSuspendNoVideoMemoryUsage) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);
  wmpi_->SetPoster(WebURL(KURL("file://example.com/sample.jpg")));

  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveMetadata);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  CycleThreads();
  EXPECT_TRUE(IsSuspended());

  // Wait until we reach the have current data state.
  WaitForReadyStateHaveCurrentData();
  // `OnPipelineSuspended()` posts demuxer memory reporting to `media_thread_`
  // and back to the main thread to update V8 external memory accounting, while
  // `WaitForReadyStateHaveCurrentData()` returns immediately if the ready state
  // was already reached during the earlier `CycleThreads()` call.
  CycleThreads();

  // The data source contains the entire file, so subtract it from the memory
  // usage to ensure there's no other memory usage.
  const int64_t data_source_size = GetDataSourceMemoryUsage();
  EXPECT_GT(data_source_size, 0);
  EXPECT_EQ(V8ExternalMemoryAccounterBase::
                GetTotalAmountOfExternalAllocatedMemoryForTesting(
                    task_environment_.isolate()),
            data_source_size);

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

// Verify that preload=metadata suspend is aborted if we know the element will
// play as soon as we reach kReadyStateHaveFutureData.
TEST_F(WebMediaPlayerImplTest, LoadPreloadMetadataSuspendCouldPlay) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(true));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);
  LoadAndWaitForCurrentData(kAudioOnlyTestFile);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(AnyNumber());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(IsSuspended());
}

TEST_F(WebMediaPlayerImplTest, IdleSuspendBeforeLoadingBegins) {
  InitializeWebMediaPlayerImpl();
  EXPECT_FALSE(delegate_.ExpireForTesting());
}

TEST_F(WebMediaPlayerImplTest,
       IdleSuspendIsDisabledIfLoadingProgressedRecently) {
  InitializeWebMediaPlayerImpl();
  tick_clock_.Advance(base::Seconds(1));
  SetTickClock(&tick_clock_);
  AddBufferedRanges();
  wmpi_->DidLoadingProgress();
  // Advance less than the loading timeout.
  tick_clock_.Advance(base::Seconds(1));
  EXPECT_FALSE(delegate_.ExpireForTesting());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(IsSuspended());
}

TEST_F(WebMediaPlayerImplTest, IdleSuspendIsEnabledIfLoadingHasStalled) {
  InitializeWebMediaPlayerImpl();
  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);
  tick_clock_.Advance(base::Seconds(1));
  SetTickClock(&tick_clock_);
  AddBufferedRanges();
  wmpi_->DidLoadingProgress();
  // Advance more than the loading timeout.
  tick_clock_.Advance(base::Seconds(4));
  EXPECT_TRUE(delegate_.ExpireForTesting());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(IsSuspended());
}

TEST_F(WebMediaPlayerImplTest, DidLoadingProgressTriggersResume) {
  // Same setup as IdleSuspendIsEnabledBeforeLoadingBegins.
  InitializeWebMediaPlayerImpl();
  SetNetworkState(WebMediaPlayer::kNetworkStateLoading);
  EXPECT_TRUE(delegate_.ExpireForTesting());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(IsSuspended());

  // Like IdleSuspendIsDisabledIfLoadingProgressedRecently, the idle timeout
  // should be rejected if it hasn't been long enough.
  AddBufferedRanges();
  wmpi_->DidLoadingProgress();
  EXPECT_FALSE(delegate_.ExpireForTesting());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(IsSuspended());
}

TEST_F(WebMediaPlayerImplTest, RequestVideoFrameCallback) {
  InitializeWebMediaPlayerImpl();

  EXPECT_CALL(*compositor_, SetOnFramePresentedCallback(_));
  RequestVideoFrameCallback();
}

TEST_F(WebMediaPlayerImplTest, UpdateFrameIfStale) {
  InitializeWebMediaPlayerImpl();

  base::RunLoop loop;
  EXPECT_CALL(*compositor_,
              UpdateCurrentFrameIfStale(
                  VideoFrameCompositor::UpdateType::kBypassClient))
      .WillOnce(RunClosure(loop.QuitClosure()));

  UpdateFrameIfStale();

  loop.Run();

  testing::Mock::VerifyAndClearExpectations(compositor_);
}

TEST_F(WebMediaPlayerImplTest, GetVideoFramePresentationMetadata) {
  InitializeWebMediaPlayerImpl();

  EXPECT_CALL(*compositor_, GetLastPresentedFrameMetadata());
  GetVideoFramePresentationMetadata();
}

TEST_F(WebMediaPlayerImplTest, OnNewFramePresentedCallback) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, OnRequestVideoFrameCallback());

  OnNewFramePresentedCallback();
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_Constructed) {
  InitializeWebMediaPlayerImpl();
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_HaveMetadata) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_HaveFutureData) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

// Ensure memory reporting is not running after an error.
TEST_F(WebMediaPlayerImplTest, ComputePlayState_PlayingError) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
  SetError();
  state = ComputePlayState();
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_Playing) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_PlayingVideoOnly) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(false, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_Underflow) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);
  SetReadyState(WebMediaPlayer::kReadyStateHaveCurrentData);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_FrameHidden) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);

  WebMediaPlayerImpl::PlayState state = ComputePlayState_FrameHidden();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_FrameHiddenAudioOnly) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);

  SetMetadata(true, false);
  WebMediaPlayerImpl::PlayState state = ComputePlayState_FrameHidden();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_FrameHiddenVideoOnly) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(false, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);

  WebMediaPlayerImpl::PlayState state = ComputePlayState_FrameHidden();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);

  SetPaused(true);
  state = ComputePlayState_FrameHidden();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_TRUE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);

  state = ComputePlayState_FrameHiddenPictureInPicture();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_FrameHiddenSuspendNoResume) {
  SetUpMediaSuspend(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(media::kResumeBackgroundVideo);

  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);
  WebMediaPlayerImpl::PlayState state = ComputePlayState_FrameHidden();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);

  SetPaused(true);
  state = ComputePlayState_FrameHidden();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_TRUE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_FrameHiddenSuspendWithResume) {
  SetUpMediaSuspend(true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(media::kResumeBackgroundVideo);

  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);

  WebMediaPlayerImpl::PlayState state = ComputePlayState_FrameHidden();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_FrameClosed) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);
  SetWasSuspendedForFrameClosed(true);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_TRUE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_PausedSeek) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetSeeking(true);
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, PausedSeekCompletionRestoresIdleState) {
  InitializeWebMediaPlayerImpl();
  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->SetRate(1.0);
  Play();

  const int player_id = delegate_.player_id();
  EXPECT_CALL(*client_, DidPlayerPaused(false)).Times(1);
  Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  ASSERT_TRUE(delegate_.IsIdle(player_id));

  base::RunLoop seek_loop;
  EXPECT_CALL(*client_, TimeChanged())
      .WillOnce(RunClosure(seek_loop.QuitClosure()));
  wmpi_->Seek(0.5);
  EXPECT_FALSE(delegate_.IsIdle(player_id));
  seek_loop.Run();

  EXPECT_TRUE(wmpi_->Paused());
  EXPECT_FALSE(wmpi_->Seeking());
  EXPECT_TRUE(delegate_.IsIdle(player_id));
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_Ended) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(false);
  SetEnded(true);

  // Before Blink pauses us (or seeks for looping content), the media session
  // should be preserved.
  WebMediaPlayerImpl::PlayState state;
  state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PLAYING, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_TRUE(state.is_memory_reporting_enabled);

  SetPaused(true);
  state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_DoesNotStaySuspended) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveMetadata);

  // Should stay suspended even though not stale or backgrounded.
  WebMediaPlayerImpl::PlayState state = ComputePlayState_Suspended();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_StaysSuspended) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);

  // Should stay suspended even though not stale or backgrounded.
  WebMediaPlayerImpl::PlayState state = ComputePlayState_Suspended();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_TRUE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_ResumeForNeedFirstFrame) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);

  // Should stay suspended even though not stale or backgrounded.
  WebMediaPlayerImpl::PlayState state = ComputePlayState_Suspended();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_TRUE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);

  wmpi_->OnBecameVisible();
  state = ComputePlayState_Suspended();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_Flinging) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);

  // Remote media via the FlingingRenderer should not be idle.
  WebMediaPlayerImpl::PlayState state = ComputePlayState_Flinging();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_FALSE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_Fullscreen) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetFullscreen(true);
  SetPaused(true);
  delegate_.SetStaleForTesting(true);

  // Fullscreen media is never suspended (Android only behavior).
  WebMediaPlayerImpl::PlayState state = ComputePlayState();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, ComputePlayState_Streaming) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetPaused(true);
  delegate_.SetStaleForTesting(true);

  // Streaming media should not suspend, even if paused, stale, and
  // backgrounded.
  WebMediaPlayerImpl::PlayState state;
  state = ComputePlayState_BackgroundedStreaming();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::PAUSED, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_FALSE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);

  // Streaming media should suspend when the tab is closed, regardless.
  SetWasSuspendedForFrameClosed(true);
  state = ComputePlayState_BackgroundedStreaming();
  EXPECT_EQ(WebMediaPlayerImpl::DelegateState::GONE, state.delegate_state);
  EXPECT_TRUE(state.is_idle);
  EXPECT_TRUE(state.is_suspended);
  EXPECT_FALSE(state.is_memory_reporting_enabled);
}

TEST_F(WebMediaPlayerImplTest, IsStreamingIfDemuxerDoesntSupportSeeking) {
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  ON_CALL(*demuxer, IsSeekable()).WillByDefault(Return(false));
  InitializeWebMediaPlayerImpl(std::move(demuxer));
  Load(kVideoOnlyTestFile);
  EXPECT_TRUE(IsStreaming());
}

TEST_F(WebMediaPlayerImplTest, IsNotStreamingIfDemuxerSupportsSeeking) {
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  ON_CALL(*demuxer, IsSeekable()).WillByDefault(Return(true));
  InitializeWebMediaPlayerImpl(std::move(demuxer));
  Load(kVideoOnlyTestFile);
  EXPECT_FALSE(IsStreaming());
}

TEST_F(WebMediaPlayerImplTest, ResumeEnded) {
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  metadata.has_audio = true;
  metadata.audio_decoder_config = TestAudioConfig::Normal();

  SetUpMediaSuspend(true);
  InitializeWebMediaPlayerImpl();

  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, true, true, _)).Times(2);

  OnMetadata(metadata);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  Play();
  // Cause PlayerGone
  Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  BackgroundPlayer(BackgroundBehaviorType::Page);

  testing::Mock::VerifyAndClearExpectations(&delegate_);

  // DidMediaMetadataChange should be called again after player gone.
  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, true, true, _));

  ForegroundPlayer(BackgroundBehaviorType::Page);
  Play();
}

TEST_F(WebMediaPlayerImplTest, AutoplayMuted) {
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  metadata.has_audio = true;
  metadata.audio_decoder_config = TestAudioConfig::Normal();

  EXPECT_CALL(*client_, WasAlwaysMuted()).WillRepeatedly(Return(true));

  InitializeWebMediaPlayerImpl();
  SetPaused(false);

  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, false, true, _));
  OnMetadata(metadata);
  testing::Mock::VerifyAndClearExpectations(client_.Get());
  testing::Mock::VerifyAndClearExpectations(&delegate_);

  EXPECT_CALL(*client_, WasAlwaysMuted()).WillRepeatedly(Return(false));
  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, true, true, _));
  wmpi_->SetVolume(1.0);
}

TEST_F(WebMediaPlayerImplTest, MediaPositionState_Playing) {
  InitializeWebMediaPlayerImpl();
  LoadAndWaitForReadyState(kAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->SetRate(1.0);
  Play();

  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(
                            1.0, kAudioOnlyTestFileDuration, base::TimeDelta(),
                            /*end_of_media=*/false));
  wmpi_->OnTimeUpdate();
}

TEST_F(WebMediaPlayerImplTest, MediaPositionState_Paused) {
  InitializeWebMediaPlayerImpl();
  LoadAndWaitForReadyState(kAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->SetRate(1.0);

  // The effective playback rate is 0.0 while paused.
  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(
                            0.0, kAudioOnlyTestFileDuration, base::TimeDelta(),
                            /*end_of_media=*/false));
  wmpi_->OnTimeUpdate();
}

TEST_F(WebMediaPlayerImplTest, MediaPositionState_PositionChange) {
  InitializeWebMediaPlayerImpl();
  LoadAndWaitForReadyState(kAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->SetRate(0.5);
  Play();

  testing::Sequence sequence;
  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(
                            0.0, kAudioOnlyTestFileDuration, base::Seconds(0.1),
                            /*end_of_media=*/false))
      .InSequence(sequence);
  wmpi_->Seek(0.1);
  wmpi_->OnTimeUpdate();

  // If we load enough data to resume playback the position should be updated.
  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(
                            0.5, kAudioOnlyTestFileDuration, base::Seconds(0.1),
                            /*end_of_media=*/false))
      .InSequence(sequence);
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->OnTimeUpdate();

  // No media time progress -> no MediaPositionState change.
  wmpi_->OnTimeUpdate();
}

TEST_F(WebMediaPlayerImplTest, MediaPositionState_EndOfMedia) {
  InitializeWebMediaPlayerImpl();
  LoadAndWaitForReadyState(kAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->SetRate(1.0);
  Play();
  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);

  testing::Sequence sequence;
  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(
                            1.0, kAudioOnlyTestFileDuration, base::TimeDelta(),
                            /*end_of_media=*/false))
      .InSequence(sequence);
  wmpi_->OnTimeUpdate();

  // If we play through to the end of media the position should be updated.
  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(
                            1.0, kAudioOnlyTestFileDuration, base::TimeDelta(),
                            /*end_of_media=*/true))
      .InSequence(sequence);
  SetEnded(true);
  wmpi_->OnTimeUpdate();
}

TEST_F(WebMediaPlayerImplTest, MediaPositionState_Underflow) {
  InitializeWebMediaPlayerImpl();
  LoadAndWaitForReadyState(kAudioOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->SetRate(1.0);
  Play();

  // Underflow will set the effective playback rate to 0.0.
  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(
                            0.0, kAudioOnlyTestFileDuration, base::TimeDelta(),
                            /*end_of_media=*/false));
  SetReadyState(WebMediaPlayer::kReadyStateHaveCurrentData);
  wmpi_->OnTimeUpdate();
}

// It's possible for current time to be infinite if the page seeks to
// |media::kInfiniteDuration| (2**64 - 1) when duration is infinite.
TEST_F(WebMediaPlayerImplTest, MediaPositionState_InfiniteCurrentTime) {
  InitializeWebMediaPlayerImpl();
  SetDuration(media::kInfiniteDuration);
  wmpi_->OnTimeUpdate();

  EXPECT_CALL(*client_,
              DidPlayerMediaPositionStateChange(0.0, media::kInfiniteDuration,
                                                media::kInfiniteDuration,
                                                /*end_of_media=*/false));
  wmpi_->Seek(media::kInfiniteDuration.InSecondsF());
  wmpi_->OnTimeUpdate();

  testing::Mock::VerifyAndClearExpectations(client_.Get());

  EXPECT_CALL(*client_, DidPlayerMediaPositionStateChange(_, _, _, _)).Times(0);
  wmpi_->OnTimeUpdate();
}

TEST_F(WebMediaPlayerImplTest, NoStreams) {
  InitializeWebMediaPlayerImpl();
  media::PipelineMetadata metadata;

  EXPECT_CALL(*client_, SetCcLayer(_)).Times(0);
  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer()).Times(0);
  EXPECT_CALL(*surface_layer_bridge_ptr_, GetSurfaceId()).Times(0);
  EXPECT_CALL(*compositor_, EnableSubmission(_, _, _)).Times(0);

  // Since there is no audio nor video to play, OnError should occur with
  // resulting network state error update, and transition to HAVE_METADATA
  // should not occur.
  EXPECT_CALL(*client_, NetworkStateChanged()).Times(1);
  EXPECT_CALL(*client_, ReadyStateChanged()).Times(0);

  // No assertions in the production code should fail.
  OnMetadata(metadata);

  EXPECT_EQ(wmpi_->GetNetworkState(), WebMediaPlayer::kNetworkStateFormatError);
  EXPECT_EQ(wmpi_->GetReadyState(), WebMediaPlayer::kReadyStateHaveNothing);
}

TEST_F(WebMediaPlayerImplTest, Encrypted) {
  InitializeWebMediaPlayerImpl();

  // To avoid PreloadMetadataLazyLoad.
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  {
    base::RunLoop run_loop;
    EXPECT_CALL(encrypted_client_,
                Encrypted(media::EmeInitDataType::WEBM, NonNullNonEmptySpan()));
    EXPECT_CALL(encrypted_client_, DidBlockPlaybackWaitingForKey());
    EXPECT_CALL(encrypted_client_, DidResumePlaybackBlockedForKey())
        .WillRepeatedly(RunClosure(run_loop.QuitClosure()));
    Load(kEncryptedVideoOnlyTestFile);
    run_loop.Run();
  }

  CreateCdm();

  // The CDM doesn't support Decryptor nor CDM ID. Pipeline startup will fail.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .Times(AnyNumber())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .Times(AnyNumber())
      .WillRepeatedly(Return(std::nullopt));

  {
    // Wait for kNetworkStateFormatError caused by Renderer initialization
    // error.
    base::RunLoop run_loop;
    EXPECT_CALL(*client_, NetworkStateChanged()).WillOnce([&] {
      if (wmpi_->GetNetworkState() == WebMediaPlayer::kNetworkStateFormatError)
        run_loop.QuitClosure().Run();
    });
    SetCdm();
    run_loop.Run();
  }
}

class WebMediaPlayerImplAudioSourceTest : public WebMediaPlayerImplTest {
 protected:
  // testing::Test:
  void TearDown() override {
    if (provider_) {
      provider_->ClearCopyAudioCallback();
      provider_->Stop();
      provider_->SetClient(nullptr);
      provider_.reset();
    }
    WebMediaPlayerImplTest::TearDown();
  }

  void InitAudioSourceFeature(bool enabled) {
    feature_list_.InitWithFeatureState(
        media::kEncryptedMediaWebAudioRestriction, enabled);
  }

  void InitMediaSourcePlayer(
      WebContentDecryptionModule* initial_cdm = nullptr) {
    InitializeWebMediaPlayerImpl(/*demuxer_override=*/nullptr, initial_cdm);
    SetLoadType(WebMediaPlayer::kLoadTypeMediaSource);
    SetMetadata(/*has_audio=*/true, /*has_video=*/true);
    provider_ = wmpi_->GetAudioSourceProvider();
    ASSERT_TRUE(provider_);
  }

  void AttachCdm() {
    EXPECT_CALL(mock_cdm_context_, GetDecryptor())
        .WillRepeatedly(Return(nullptr));
    CreateCdm();
    SetCdm();
  }

  void StartProvider(bool attach_client = false) {
    ASSERT_TRUE(provider_);
    params_ = CreateTestAudioParameters();
    provider_->Initialize(params_, &render_callback_);
    if (attach_client) {
      AttachAudioClient();
    }
    provider_->Start();
    provider_->Play();
  }

  void AttachAudioClient() {
    ASSERT_TRUE(provider_);
    provider_->SetClient(&audio_client_);
    EXPECT_TRUE(audio_client_.WaitForFormat());
  }

  void AttachCopyAudioCallback() {
    ASSERT_TRUE(provider_);
    provider_->SetCopyAudioCallback(base::BindLambdaForTesting(
        [this](std::unique_ptr<media::AudioBus> bus,
               uint32_t /*frames_delayed*/,
               int /*sample_rate*/) { copied_bus_ = std::move(bus); }));
  }

  base::test::ScopedFeatureList feature_list_;
  media::AudioParameters params_;
  FixedSamplesRenderCallback render_callback_{kTestAudioSamples};
  TestAudioSourceProviderClient audio_client_;
  scoped_refptr<WebAudioSourceProviderImpl> provider_;
  std::unique_ptr<media::AudioBus> copied_bus_;
};

TEST_F(WebMediaPlayerImplAudioSourceTest, MutedWhenCdmAttachedBeforeClient) {
  InitAudioSourceFeature(/*enabled=*/true);
  InitMediaSourcePlayer();
  AttachCdm();
  CycleThreads();
  StartProvider();

  // Regular playback without a WebAudio client remains unmuted after CDM
  // attachment.
  auto sink_bus = media::AudioBus::Create(params_);
  sink_bus->Zero();
  EXPECT_EQ(provider_->RenderForTesting(sink_bus.get()),
            static_cast<int>(kTestAudioSamples.size()));
  ExpectSamplesEqual(sink_bus->channel(0), kTestAudioSamples);

  AttachAudioClient();
  ExpectAllZero(ProvideAudioInput(provider_.get()));
}

TEST_F(WebMediaPlayerImplAudioSourceTest, NotMutedWhenFeatureDisabled) {
  InitAudioSourceFeature(/*enabled=*/false);
  InitMediaSourcePlayer();
  AttachCdm();
  CycleThreads();
  StartProvider(/*attach_client=*/true);

  ExpectSamplesEqual(ProvideAudioInput(provider_.get()), kTestAudioSamples);
}

TEST_F(WebMediaPlayerImplAudioSourceTest, MutedOnSetCdm) {
  InitAudioSourceFeature(/*enabled=*/true);
  InitMediaSourcePlayer();
  StartProvider(/*attach_client=*/true);

  ExpectSamplesEqual(ProvideAudioInput(provider_.get()), kTestAudioSamples);

  AttachCdm();
  ExpectAllZero(ProvideAudioInput(provider_.get()));

  CycleThreads();
  ExpectAllZero(ProvideAudioInput(provider_.get()));
}

TEST_F(WebMediaPlayerImplAudioSourceTest, MutedWithInitialCdm) {
  InitAudioSourceFeature(/*enabled=*/true);
  CreateCdm();
  EXPECT_CALL(*mock_cdm_, GetCdmContext())
      .WillRepeatedly(Return(&mock_cdm_context_));
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));

  InitMediaSourcePlayer(web_cdm_.get());
  StartProvider(/*attach_client=*/true);

  ExpectAllZero(ProvideAudioInput(provider_.get()));
  CycleThreads();
}

TEST_F(WebMediaPlayerImplAudioSourceTest, CopyAudioMutedOnSetCdm) {
  InitAudioSourceFeature(/*enabled=*/true);
  InitMediaSourcePlayer();
  StartProvider();
  AttachCopyAudioCallback();

  auto sink_bus = media::AudioBus::Create(params_);
  provider_->RenderForTesting(sink_bus.get());
  ASSERT_TRUE(copied_bus_);
  ExpectSamplesEqual(copied_bus_->channel(0), kTestAudioSamples);

  AttachCdm();

  copied_bus_.reset();
  provider_->RenderForTesting(sink_bus.get());
  ExpectSamplesEqual(sink_bus->channel(0), kTestAudioSamples);
  ASSERT_TRUE(copied_bus_);
  ExpectAllZero(copied_bus_->channel(0));
  CycleThreads();
}

TEST_F(WebMediaPlayerImplAudioSourceTest,
       CopyAudioNotMutedWhenFeatureDisabled) {
  InitAudioSourceFeature(/*enabled=*/false);
  InitMediaSourcePlayer();
  AttachCdm();
  CycleThreads();
  StartProvider();
  AttachCopyAudioCallback();

  auto sink_bus = media::AudioBus::Create(params_);
  provider_->RenderForTesting(sink_bus.get());
  ASSERT_TRUE(copied_bus_);
  ExpectSamplesEqual(copied_bus_->channel(0), kTestAudioSamples);
}

TEST_F(WebMediaPlayerImplTest, Waiting_NoDecryptionKey) {
  InitializeWebMediaPlayerImpl();

  // Use non-encrypted file here since we don't have a CDM. Otherwise pipeline
  // initialization will stall waiting for a CDM to be set.
  LoadAndWaitForCurrentData(kVideoOnlyTestFile);

  EXPECT_CALL(encrypted_client_, DidBlockPlaybackWaitingForKey());
  EXPECT_CALL(encrypted_client_, DidResumePlaybackBlockedForKey());

  OnWaiting(media::WaitingReason::kNoDecryptionKey);
}

TEST_F(WebMediaPlayerImplTest, Waiting_SecureSurfaceLost) {
  InitializeWebMediaPlayerImpl();

  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  wmpi_->SetRate(1.0);
  Play();

  EXPECT_FALSE(IsSuspended());

  OnWaiting(media::WaitingReason::kSecureSurfaceLost);
  EXPECT_TRUE(IsSuspended());
}

ACTION(ReportHaveEnough) {
  arg0->OnBufferingStateChange(media::BUFFERING_HAVE_ENOUGH,
                               media::BUFFERING_CHANGE_REASON_UNKNOWN);
}

ACTION(ReportHardwareContextReset) {
  arg0->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
}

ACTION_P2(CaptureInitCallback, out_cb, quit_closure) {
  *out_cb = base::BindPostTaskToCurrentDefault(std::move(arg2));
  quit_closure.Run();
}

#if BUILDFLAG(IS_WIN)

// Tests that for encrypted media, when a CDM is attached that requires
// MediaFoundationRenderer, the pipeline will fallback to create a new Renderer
// for RendererType::kMediaFoundation.
TEST_F(WebMediaPlayerImplTest, FallbackToMediaFoundationRenderer) {
  InitializeWebMediaPlayerImpl();
  // To avoid PreloadMetadataLazyLoad.
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  // Use MockRendererFactory for kMediaFoundation where the created Renderer
  // will take the CDM, complete Renderer initialization and report HAVE_ENOUGH
  // so that WMPI can reach kReadyStateHaveCurrentData.
  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>();
        EXPECT_CALL(*mock_renderer, OnSetCdm(_, _))
            .WillOnce(RunOnceCallback<1>(true));
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            WithArg<1>(ReportHaveEnough())));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kMediaFoundation,
                                         std::move(mock_renderer_factory));

  // Create and set CDM. The CDM doesn't support a Decryptor and requires Media
  // Foundation Renderer.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .WillRepeatedly(Return(media::RendererType::kMediaFoundation));

  CreateCdm();
  SetCdm();

  // Load encrypted media and expect encrypted event.
  EXPECT_CALL(encrypted_client_,
              Encrypted(media::EmeInitDataType::WEBM, NonNullNonEmptySpan()));

  base::RunLoop run_loop;
  // MediaFoundationRenderer doesn't use AudioService.
  EXPECT_CALL(*client_, DidUseAudioServiceChange(/*uses_audio_service=*/false))
      .WillOnce(RunClosure(run_loop.QuitWhenIdleClosure()));
  Load(kEncryptedVideoOnlyTestFile);
  run_loop.Run();

  // Wait until we reach the have current data state.
  WaitForReadyStateHaveCurrentData();
}

// Tests that when PIPELINE_ERROR_HARDWARE_CONTEXT_RESET happens, the pipeline
// will suspend/resume the pipeline, which will create a new Renderer.
TEST_F(WebMediaPlayerImplTest, PipelineErrorHardwareContextReset) {
  InitializeWebMediaPlayerImpl();
  // To avoid PreloadMetadataLazyLoad.
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop run_loop;

  // Use MockRendererFactory which will create two Renderers. The first will
  // report a PIPELINE_ERROR_HARDWARE_CONTEXT_RESET after initialization. The
  // second one will initialize normally and quit the loop to complete the test.
  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>();
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            WithArg<1>(ReportHardwareContextReset())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>();
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            RunClosure(run_loop.QuitClosure())));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kTest,
                                         std::move(mock_renderer_factory));
  renderer_factory_selector_->SetBaseRendererType(media::RendererType::kTest);

  Load(kVideoOnlyTestFile);
  run_loop.Run();
}

// Same as above, but tests that when PIPELINE_ERROR_HARDWARE_CONTEXT_RESET
// happens twice, the pipeline will suspend/resume the pipeline only for the
// first one, which will create a new Renderer. For the second one, we will
// stop and fail with PIPELINE_ERROR_HARDWARE_CONTEXT_RESET error code. See
// https://crbug.com/40272221 for the context.
TEST_F(WebMediaPlayerImplTest, PipelineErrorHardwareContextReset_Twice) {
  InitializeWebMediaPlayerImpl();
  // To avoid PreloadMetadataLazyLoad.
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop run_loop;

  // Use MockRendererFactory which will create two Renderers. The first one
  // will report a PIPELINE_ERROR_HARDWARE_CONTEXT_RESET after initialization.
  // The second one will report the same error again after initialization, but
  // this time we will stop and quit the loop to complete the test.
  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>();
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            WithArg<1>(ReportHardwareContextReset())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>();
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(
                                media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET),
                            WithArg<1>(ReportHardwareContextReset()),
                            RunClosure(run_loop.QuitClosure())));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kTest,
                                         std::move(mock_renderer_factory));
  renderer_factory_selector_->SetBaseRendererType(media::RendererType::kTest);

  Load(kVideoOnlyTestFile);
  run_loop.Run();
}

TEST_F(WebMediaPlayerImplTest,
       PipelineErrorHardwareContextReset_TwoRenderersCreated) {
  InitializeWebMediaPlayerImpl();
  // To avoid PreloadMetadataLazyLoad.
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop run_loop;

  // Use MockRendererFactory which will create two MediaFoundation renderers.
  // The first one will report a PIPELINE_ERROR_HARDWARE_CONTEXT_RESET after
  // initialization. The second one will initialize normally and quit the loop
  // to complete the test.
  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnSetCdm(_, _))
            .WillOnce(RunOnceCallback<1>(true));
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            WithArg<1>(ReportHardwareContextReset())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            RunClosure(run_loop.QuitClosure())));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kMediaFoundation,
                                         std::move(mock_renderer_factory));

  // Create and set CDM. The CDM doesn't support a Decryptor and requires Media
  // Foundation Renderer.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .WillRepeatedly(Return(media::RendererType::kMediaFoundation));

  CreateCdm();
  SetCdm();

  Load(kEncryptedVideoOnlyTestFile);

  // Load encrypted media and expect encrypted event.
  EXPECT_CALL(encrypted_client_,
              Encrypted(media::EmeInitDataType::WEBM, NonNullNonEmptySpan()));

  run_loop.Run();
}

// Test the case where a hardware context reset happens first, the video is
// playing, and the video is not recovered by a subsequent error after resuming
// from the hardware context reset. Steps: a) A hardware context reset happens
// -> b) Playing video -> c) A pipeline decode error happens -> d) The video is
// not recovered and terminated.
TEST_F(WebMediaPlayerImplTest,
       PipelineErrorHardwareContextReset_PlayingVideo_NotRecovered) {
  base::HistogramTester histogram_tester;
  // To avoid PreloadMetadataLazyLoad.
  InitializeWebMediaPlayerImpl();
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop run_loop_1st_renderer;
  base::RunLoop run_loop_2nd_renderer;
  base::RunLoop init_loop;

  media::RendererClient* renderer_client = nullptr;
  // Shared time variable to capture the seek time in the mock.
  auto current_time = std::make_shared<base::TimeDelta>(base::Seconds(0));

  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnSetCdm(_, _))
            .WillOnce(RunOnceCallback<1>(true));
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            testing::SaveArg<1>(&renderer_client),
                            RunClosure(init_loop.QuitClosure())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        run_loop_1st_renderer.Quit();
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        // Capture the seek time so GetMediaTime returns the updated value
        // when the pipeline suspends (which saves the resume time).
        EXPECT_CALL(*mock_renderer, StartPlayingFrom(_))
            .WillOnce(DoAll(
                [current_time](base::TimeDelta time) { *current_time = time; },
                base::test::RunClosure(
                    run_loop_2nd_renderer.QuitWhenIdleClosure())));
        EXPECT_CALL(*mock_renderer, GetMediaTime())
            .WillRepeatedly([current_time]() { return *current_time; });
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(RunOnceCallback<2>(media::PIPELINE_OK));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kMediaFoundation,
                                         std::move(mock_renderer_factory));

  // Create and set CDM. The CDM doesn't support a Decryptor and requires Media
  // Foundation Renderer.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .WillRepeatedly(Return(media::RendererType::kMediaFoundation));

  CreateCdm();
  SetCdm();

  Load(kEncryptedVideoOnlyTestFile);

  // Load encrypted media and expect encrypted event.
  EXPECT_CALL(encrypted_client_,
              Encrypted(media::EmeInitDataType::WEBM, NonNullNonEmptySpan()));

  // Wait for the first renderer to initialize so we have the client.
  init_loop.Run();
  ASSERT_TRUE(renderer_client);

  // Now trigger the hardware context reset error.
  base::RunLoop run_loop_hardware_context_reset;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
        run_loop_hardware_context_reset.Quit();
      }));
  run_loop_hardware_context_reset.Run();

  // Wait for the first renderer loop to finish (triggered by 2nd creation).
  run_loop_1st_renderer.Run();

  // Cycle threads to ensure 'OnStartDone' runs on main thread and pipeline
  // state transitions to PLAYING (stable).
  CycleThreads();

  // Simulate user interaction to put the player in a playing state.
  wmpi_->Seek(0.5);
  wmpi_->Play();
  wmpi_->OnTimeUpdate();

  // Cycle threads to ensure the Seek task runs on the media thread.
  // This triggers mock_renderer->StartPlayingFrom(0.5), updating *current_time.
  CycleThreads();

  // Wait for the second renderer to fail and complete the test.
  run_loop_2nd_renderer.Run();

  // Now trigger the pipeline decode error.
  base::RunLoop run_loop_decode_error;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_DECODE);
        run_loop_decode_error.Quit();
      }));
  run_loop_decode_error.Run();

  CycleThreads();

  // Destroy wmpi_ to ensure destructor metrics are recorded.
  EXPECT_CALL(*client_, SetCcLayer(testing::_)).Times(1).RetiresOnSaturation();
  wmpi_->Shutdown();
  wmpi_.reset();
  CycleThreads();

  histogram_tester.ExpectBucketCount(kLastPipelineStatusUmaName,
                                     media::PIPELINE_ERROR_DECODE, 1);
  histogram_tester.ExpectTimeBucketCount(
      kTimeDeltaSinceLastHardwareContextResetUmaName, base::Milliseconds(500),
      1);
}

// Test the case where a hardware context reset happens first, the video is
// playing, and the video is recovered without any subsequent errors after
// resuming from the hardware context reset. Steps: a) A hardware context reset
// happens -> b) Playing video -> c) The video is recovered and terminated.
TEST_F(WebMediaPlayerImplTest,
       PipelineErrorHardwareContextReset_PlayingVideo_Recovered) {
  base::HistogramTester histogram_tester;
  // To avoid PreloadMetadataLazyLoad.
  InitializeWebMediaPlayerImpl();
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop run_loop_1st_renderer;
  base::RunLoop run_loop_2nd_renderer;
  base::RunLoop init_loop;

  media::RendererClient* renderer_client = nullptr;
  // Shared time variable to capture the seek time in the mock.
  auto current_time = std::make_shared<base::TimeDelta>(base::Seconds(0));

  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnSetCdm(_, _))
            .WillOnce(RunOnceCallback<1>(true));
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            testing::SaveArg<1>(&renderer_client),
                            RunClosure(init_loop.QuitClosure())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        run_loop_1st_renderer.Quit();
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        // Capture the seek time so GetMediaTime returns the updated value
        // when the pipeline suspends (which saves the resume time).
        EXPECT_CALL(*mock_renderer, StartPlayingFrom(_))
            .WillOnce(DoAll(
                [current_time](base::TimeDelta time) { *current_time = time; },
                base::test::RunClosure(
                    run_loop_2nd_renderer.QuitWhenIdleClosure())));
        EXPECT_CALL(*mock_renderer, GetMediaTime())
            .WillRepeatedly([current_time]() { return *current_time; });
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(RunOnceCallback<2>(media::PIPELINE_OK));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kMediaFoundation,
                                         std::move(mock_renderer_factory));

  // Create and set CDM. The CDM doesn't support a Decryptor and requires Media
  // Foundation Renderer.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .WillRepeatedly(Return(media::RendererType::kMediaFoundation));

  CreateCdm();
  SetCdm();

  Load(kEncryptedVideoOnlyTestFile);

  // Load encrypted media and expect encrypted event.
  EXPECT_CALL(encrypted_client_,
              Encrypted(media::EmeInitDataType::WEBM, NonNullNonEmptySpan()));

  // Wait for the first renderer to initialize so we have the client.
  init_loop.Run();
  ASSERT_TRUE(renderer_client);

  // Now trigger the hardware context reset error.
  base::RunLoop run_loop_hardware_context_reset;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
        run_loop_hardware_context_reset.Quit();
      }));
  run_loop_hardware_context_reset.Run();

  // Wait for the first renderer loop to finish (triggered by 2nd creation).
  run_loop_1st_renderer.Run();

  // Cycle threads to ensure 'OnStartDone' runs on main thread and pipeline
  // state transitions to PLAYING (stable).
  CycleThreads();

  // Simulate user interaction to put the player in a playing state.
  wmpi_->Seek(0.5);
  wmpi_->Play();
  wmpi_->OnTimeUpdate();

  // Cycle threads to ensure the Seek task runs on the media thread.
  // This triggers mock_renderer->StartPlayingFrom(0.5), updating *current_time.
  CycleThreads();

  // Wait for the second renderer to fail and complete the test.
  run_loop_2nd_renderer.Run();

  CycleThreads();

  // Destroy wmpi_ to ensure destructor metrics are recorded.
  EXPECT_CALL(*client_, SetCcLayer(testing::_)).Times(1).RetiresOnSaturation();
  wmpi_->Shutdown();
  wmpi_.reset();
  CycleThreads();

  histogram_tester.ExpectBucketCount(kLastPipelineStatusUmaName,
                                     media::PIPELINE_OK, 1);
  histogram_tester.ExpectTotalCount(
      kTimeDeltaSinceLastHardwareContextResetUmaName, 0);
}

// Test the case where a hardware context reset happens first, the video is not
// recovered by a subsequent hardware context reset after resuming from the
// hardware context reset while the video is paused, and then terminated without
// any additional error. Steps: a) A hardware context reset happens
// -> b) Paused video -> c) Another hardware context reset happens (we can't
// conclude whether it is failed to recover or not since the video is paused) ->
// d) The video is not recovered but terminated.
TEST_F(WebMediaPlayerImplTest,
       PipelineErrorHardwareContextReset_PausedVideo_InconclusiveRecovery) {
  base::HistogramTester histogram_tester;
  // To avoid PreloadMetadataLazyLoad.
  InitializeWebMediaPlayerImpl();
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop run_loop_1st_renderer;
  base::RunLoop run_loop_2nd_renderer;
  base::RunLoop run_loop_3rd_renderer;
  base::RunLoop init_loop;

  media::RendererClient* renderer_client = nullptr;
  // Shared time variable to capture the seek time in the mock.
  auto current_time = std::make_shared<base::TimeDelta>(base::Seconds(0));

  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnSetCdm(_, _))
            .WillOnce(RunOnceCallback<1>(true));
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            testing::SaveArg<1>(&renderer_client),
                            RunClosure(init_loop.QuitClosure())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        run_loop_1st_renderer.Quit();
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            RunClosure(run_loop_2nd_renderer.QuitClosure())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            RunClosure(run_loop_3rd_renderer.QuitClosure())));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kMediaFoundation,
                                         std::move(mock_renderer_factory));

  // Create and set CDM. The CDM doesn't support a Decryptor and requires Media
  // Foundation Renderer.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .WillRepeatedly(Return(media::RendererType::kMediaFoundation));

  CreateCdm();
  SetCdm();

  Load(kEncryptedVideoOnlyTestFile);

  // Load encrypted media and expect encrypted event.
  EXPECT_CALL(encrypted_client_,
              Encrypted(media::EmeInitDataType::WEBM, NonNullNonEmptySpan()));

  // Wait for the first renderer to initialize so we have the client.
  init_loop.Run();
  ASSERT_TRUE(renderer_client);

  // Now trigger the hardware context reset error.
  base::RunLoop run_loop_hardware_context_reset;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
        run_loop_hardware_context_reset.Quit();
      }));
  run_loop_hardware_context_reset.Run();

  // Wait for the first renderer loop to finish (triggered by 2nd creation).
  run_loop_1st_renderer.Run();

  // Simulate user interaction to put the player in pause state.
  CycleThreads();
  wmpi_->Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  CycleThreads();

  // Wait for the second renderer to fail.
  run_loop_2nd_renderer.Run();

  // Now trigger the 2nd hardware context reset error while the video is paused.
  base::RunLoop run_loop_hardware_context_reset_2nd;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
        run_loop_hardware_context_reset_2nd.Quit();
      }));
  run_loop_hardware_context_reset_2nd.Run();

  // Wait for the third renderer to complete the test.
  run_loop_3rd_renderer.Run();

  CycleThreads();

  // Destroy wmpi_ to ensure destructor metrics are recorded.
  EXPECT_CALL(*client_, SetCcLayer(testing::_)).Times(1).RetiresOnSaturation();
  wmpi_->Shutdown();
  wmpi_.reset();
  CycleThreads();

  // Since the video is paused when the 2nd hardware context reset happens, we
  // can't conclude whether it is failed to recover or not. So we will just
  // record PIPELINE_OK for the last pipeline status.
  histogram_tester.ExpectBucketCount(kLastPipelineStatusUmaName,
                                     media::PIPELINE_OK, 1);
  histogram_tester.ExpectTotalCount(
      kTimeDeltaSinceLastHardwareContextResetUmaName, 0);
}

// Test the case where a hardware context reset happens first, the video is not
// recovered by a subsequent hardware context reset after resuming from the
// hardware context reset while the video is paused, and then the video is
// playing (only 1 ms advanced) but another hardware context reset happens.
// Steps: a) A hardware context reset happens -> b) Paused video -> c) Another
// hardware context reset happens (we can't conclude whether it is failed to
// recover or not since the video is paused) -> d) The video is playing (only 1
// ms advanced) -> e) Another hardware context reset happens -> f) The video is
// not recovered but terminated.
TEST_F(WebMediaPlayerImplTest,
       PipelineErrorHardwareContextReset_PausedVideo_NotRecovered) {
  base::HistogramTester histogram_tester;
  // To avoid PreloadMetadataLazyLoad.
  InitializeWebMediaPlayerImpl();
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop run_loop_1st_renderer;
  base::RunLoop run_loop_2nd_renderer;
  base::RunLoop run_loop_3rd_renderer;
  base::RunLoop init_loop;

  media::RendererClient* renderer_client = nullptr;
  // Shared time variable to capture the seek time in the mock.
  auto current_time = std::make_shared<base::TimeDelta>(base::Seconds(0));

  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(testing::WithoutArgs([&]() {
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        EXPECT_CALL(*mock_renderer, OnSetCdm(_, _))
            .WillOnce(RunOnceCallback<1>(true));
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                            testing::SaveArg<1>(&renderer_client),
                            RunClosure(init_loop.QuitClosure())));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        run_loop_1st_renderer.Quit();
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        // Capture the seek time so GetMediaTime returns the updated value
        // when the pipeline suspends (which saves the resume time).
        EXPECT_CALL(*mock_renderer, StartPlayingFrom(_))
            .WillOnce(DoAll(
                [current_time](base::TimeDelta time) { *current_time = time; },
                base::test::RunClosure(
                    run_loop_2nd_renderer.QuitWhenIdleClosure())));
        EXPECT_CALL(*mock_renderer, GetMediaTime())
            .WillRepeatedly([current_time]() { return *current_time; });
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(RunOnceCallback<2>(media::PIPELINE_OK));
        return mock_renderer;
      }))
      .WillOnce(testing::WithoutArgs([&]() {
        run_loop_2nd_renderer.Quit();
        auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
            media::RendererType::kMediaFoundation);
        // Capture the seek time so GetMediaTime returns the updated value
        // when the pipeline suspends (which saves the resume time).
        EXPECT_CALL(*mock_renderer, StartPlayingFrom(_))
            .WillOnce(DoAll(
                [current_time](base::TimeDelta time) { *current_time = time; },
                base::test::RunClosure(
                    run_loop_3rd_renderer.QuitWhenIdleClosure())));
        EXPECT_CALL(*mock_renderer, GetMediaTime())
            .WillRepeatedly([current_time]() { return *current_time; });
        EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
            .WillOnce(RunOnceCallback<2>(media::PIPELINE_OK));
        return mock_renderer;
      }));

  renderer_factory_selector_->AddFactory(media::RendererType::kMediaFoundation,
                                         std::move(mock_renderer_factory));

  // Create and set CDM. The CDM doesn't support a Decryptor and requires Media
  // Foundation Renderer.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .WillRepeatedly(Return(media::RendererType::kMediaFoundation));

  CreateCdm();
  SetCdm();

  Load(kEncryptedVideoOnlyTestFile);

  // Load encrypted media and expect encrypted event.
  EXPECT_CALL(encrypted_client_,
              Encrypted(media::EmeInitDataType::WEBM, NonNullNonEmptySpan()));

  // Wait for the first renderer to initialize so we have the client.
  init_loop.Run();
  ASSERT_TRUE(renderer_client);

  // Now trigger the hardware context reset error.
  base::RunLoop run_loop_hardware_context_reset;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
        run_loop_hardware_context_reset.Quit();
      }));
  run_loop_hardware_context_reset.Run();

  // Wait for the first renderer loop to finish (triggered by 2nd creation).
  run_loop_1st_renderer.Run();

  // Simulate user interaction to put the player in pause state.
  CycleThreads();
  wmpi_->Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  CycleThreads();

  // Wait for the second renderer to fail.
  run_loop_2nd_renderer.Run();

  // Now trigger the 2nd hardware context reset error while the video is paused.
  base::RunLoop run_loop_hardware_context_reset_2nd;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
        run_loop_hardware_context_reset_2nd.Quit();
      }));
  run_loop_hardware_context_reset_2nd.Run();

  // Cycle threads to ensure 'OnStartDone' runs on main thread and pipeline
  // state transitions to PLAYING (stable).
  CycleThreads();

  // Simulate user interaction to put the player in a playing state.
  wmpi_->Seek(0.001);
  wmpi_->Play();
  wmpi_->OnTimeUpdate();

  // Cycle threads to ensure the Seek task runs on the media thread.
  // This triggers mock_renderer->StartPlayingFrom(0.001), updating
  // *current_time.
  CycleThreads();

  // Wait for the third renderer to complete the test.
  run_loop_3rd_renderer.Run();

  // Now trigger the 3rd hardware context reset error while the video is
  // playing.
  base::RunLoop run_loop_hardware_context_reset_3rd;
  media_thread_.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        renderer_client->OnError(media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET);
        run_loop_hardware_context_reset_3rd.Quit();
      }));
  run_loop_hardware_context_reset_3rd.Run();

  CycleThreads();

  // Destroy wmpi_ to ensure destructor metrics are recorded.
  EXPECT_CALL(*client_, SetCcLayer(testing::_)).Times(1).RetiresOnSaturation();
  wmpi_->Shutdown();
  wmpi_.reset();
  CycleThreads();

  // Since the video is playing (unpaused) when the 3rd hardware context reset
  // happens, we can conclude as unrecoverable. So we will record
  // PIPELINE_ERROR_HARDWARE_CONTEXT_RESET for the last pipeline status with the
  // time delta.
  histogram_tester.ExpectBucketCount(
      kLastPipelineStatusUmaName, media::PIPELINE_ERROR_HARDWARE_CONTEXT_RESET,
      1);
  histogram_tester.ExpectTimeBucketCount(
      kTimeDeltaSinceLastHardwareContextResetUmaName, base::Milliseconds(1), 1);
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(WebMediaPlayerImplTest, LateSetCdmSwitchesRenderer) {
  InitializeWebMediaPlayerImpl();
  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);

  base::RunLoop switch_loop;
  auto mock_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
      media::RendererType::kMediaFoundation);
  EXPECT_CALL(*mock_renderer, OnSetCdm(&mock_cdm_context_, _))
      .WillOnce(RunOnceCallback<1>(true));
  EXPECT_CALL(*mock_renderer, OnInitialize(_, _, _))
      .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                      WithArg<1>(ReportHaveEnough()),
                      RunClosure(switch_loop.QuitClosure())));

  auto mock_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*mock_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(Return(std::move(mock_renderer)));
  renderer_factory_selector_->AddFactory(media::RendererType::kMediaFoundation,
                                         std::move(mock_renderer_factory));

  // Start clear playback on the default renderer.
  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveEnoughData);
  Play();
  CycleThreads();
  EXPECT_EQ(media::RendererType::kRendererImpl, GetRendererType());

  // Attach a CDM that requires a different renderer while playback is active.
  EXPECT_CALL(mock_cdm_context_, GetDecryptor())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(mock_cdm_context_, GetRequiredRendererType())
      .WillRepeatedly(Return(media::RendererType::kMediaFoundation));
  EXPECT_CALL(*client_, DidUseAudioServiceChange(/*uses_audio_service=*/false));

  CreateCdm();
  SetCdm();

  switch_loop.Run();
  CycleThreads();
  EXPECT_EQ(media::RendererType::kMediaFoundation, GetRendererType());
  EXPECT_TRUE(HasCdmContextRef());
  EXPECT_FALSE(IsSuspended());
  EXPECT_FALSE(HasPendingSuspendResumeCycle());
  EXPECT_EQ(WebMediaPlayer::kNetworkStateLoaded, wmpi_->GetNetworkState());
}

TEST_F(WebMediaPlayerImplTest,
       OnRendererSwitchRequiredDuringPreloadMetadataStartup) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(*client_, CouldPlayIfEnoughData()).WillRepeatedly(Return(false));
  wmpi_->SetPreload(WebMediaPlayer::kPreloadMetaData);
  wmpi_->OnBecameVisible();

  // Pause the initial renderer's Initialize() so OnRendererSwitchRequired() can
  // run while Start() is still in progress, then complete on the resumed one.
  base::RunLoop init_started_loop;
  media::PipelineStatusCallback init_cb;
  auto initial_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
      media::RendererType::kTest);
  EXPECT_CALL(*initial_renderer, OnInitialize(_, _, _))
      .WillOnce(CaptureInitCallback(&init_cb, init_started_loop.QuitClosure()));

  base::RunLoop resume_loop;
  auto resumed_renderer = std::make_unique<NiceMock<media::MockRenderer>>(
      media::RendererType::kTest);
  EXPECT_CALL(*resumed_renderer, OnInitialize(_, _, _))
      .WillOnce(DoAll(RunOnceCallback<2>(media::PIPELINE_OK),
                      WithArg<1>(ReportHaveEnough()),
                      RunClosure(resume_loop.QuitClosure())));

  auto test_renderer_factory = std::make_unique<media::MockRendererFactory>();
  EXPECT_CALL(*test_renderer_factory, CreateRenderer(_, _, _, _, _, _))
      .WillOnce(Return(std::move(initial_renderer)))
      .WillOnce(Return(std::move(resumed_renderer)));
  renderer_factory_selector_->AddFactory(media::RendererType::kTest,
                                         std::move(test_renderer_factory));
  renderer_factory_selector_->SetBaseRendererType(media::RendererType::kTest);

  Load(kVideoOnlyTestFile);
  init_started_loop.Run();
  CycleThreads();
  EXPECT_TRUE(AttemptingSuspendedStart());

  // Trigger a renderer switch during startup and simulate frame 0 rendering
  // before Start() finishes and runs the queued Suspend().
  OnRendererSwitchRequired();
  EXPECT_FALSE(AttemptingSuspendedStart());
  OnFirstFrame();
  std::move(init_cb).Run(media::PIPELINE_OK);

  resume_loop.Run();
  CycleThreads();
  EXPECT_FALSE(wmpi_->DidLazyLoad());
  EXPECT_FALSE(IsSuspended());
  EXPECT_FALSE(HasPendingSuspendResumeCycle());
}

TEST_F(WebMediaPlayerImplTest, VideoConfigChange) {
  InitializeWebMediaPlayerImpl();
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::NormalCodecProfile(
      media::VideoCodec::kVP9, media::VP9PROFILE_PROFILE0);
  metadata.natural_size = gfx::Size(320, 240);

  // Arrival of metadata should trigger creation of reporter with video config
  // with profile matching test config.
  OnMetadata(metadata);
  VideoDecodeStatsReporter* last_reporter = GetVideoStatsReporter();
  ASSERT_NE(nullptr, last_reporter);
  ASSERT_EQ(media::VP9PROFILE_PROFILE0, GetVideoStatsReporterCodecProfile());

  // Changing the codec profile should trigger recreation of the reporter.
  auto new_profile_config = TestVideoConfig::NormalCodecProfile(
      media::VideoCodec::kVP9, media::VP9PROFILE_PROFILE1);
  OnVideoConfigChange(new_profile_config);
  ASSERT_EQ(media::VP9PROFILE_PROFILE1, GetVideoStatsReporterCodecProfile());
  ASSERT_NE(last_reporter, GetVideoStatsReporter());
  last_reporter = GetVideoStatsReporter();

  // Changing the codec (implies changing profile) should similarly trigger
  // recreation of the reporter.
  auto new_codec_config =
      TestVideoConfig::NormalCodecProfile(media::VideoCodec::kVP8);
  OnVideoConfigChange(new_codec_config);
  ASSERT_EQ(media::VP8PROFILE_MIN, GetVideoStatsReporterCodecProfile());
  ASSERT_NE(last_reporter, GetVideoStatsReporter());
  last_reporter = GetVideoStatsReporter();

  // Changing other aspects of the config (like colorspace) should not trigger
  // recreation of the reporter
  media::VideoDecoderConfig new_color_config =
      TestVideoConfig::NormalWithColorSpace(media::VideoCodec::kVP8,
                                            media::VideoColorSpace::REC709());
  ASSERT_EQ(media::VP8PROFILE_MIN, new_color_config.profile());
  OnVideoConfigChange(new_color_config);
  ASSERT_EQ(last_reporter, GetVideoStatsReporter());
  ASSERT_EQ(media::VP8PROFILE_MIN, GetVideoStatsReporterCodecProfile());

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest, NaturalSizeChange) {
  InitializeWebMediaPlayerImpl();
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::NormalCodecProfile(
      media::VideoCodec::kVP8, media::VP8PROFILE_MIN);
  metadata.natural_size = gfx::Size(320, 240);

  OnMetadata(metadata);
  ASSERT_EQ(gfx::Size(320, 240), wmpi_->NaturalSize());

  // Arrival of metadata should trigger creation of reporter with original size.
  VideoDecodeStatsReporter* orig_stats_reporter = GetVideoStatsReporter();
  ASSERT_NE(nullptr, orig_stats_reporter);
  ASSERT_TRUE(
      orig_stats_reporter->MatchesBucketedNaturalSize(gfx::Size(320, 240)));

  EXPECT_CALL(*client_, SizeChanged());
  OnVideoNaturalSizeChange(gfx::Size(1920, 1080));
  ASSERT_EQ(gfx::Size(1920, 1080), wmpi_->NaturalSize());

  // New natural size triggers new reporter to be created.
  ASSERT_NE(orig_stats_reporter, GetVideoStatsReporter());
  ASSERT_TRUE(GetVideoStatsReporter()->MatchesBucketedNaturalSize(
      gfx::Size(1920, 1080)));

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest, NaturalSizeChange_Rotated) {
  InitializeWebMediaPlayerImpl();
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config =
      TestVideoConfig::NormalRotated(media::VIDEO_ROTATION_90);
  metadata.natural_size = gfx::Size(320, 240);

  OnMetadata(metadata);
  ASSERT_EQ(gfx::Size(320, 240), wmpi_->NaturalSize());

  // Arrival of metadata should trigger creation of reporter with original size.
  VideoDecodeStatsReporter* orig_stats_reporter = GetVideoStatsReporter();
  ASSERT_NE(nullptr, orig_stats_reporter);
  ASSERT_TRUE(
      orig_stats_reporter->MatchesBucketedNaturalSize(gfx::Size(320, 240)));

  EXPECT_CALL(*client_, SizeChanged());
  // For 90/270deg rotations, the natural size should be transposed.
  OnVideoNaturalSizeChange(gfx::Size(1920, 1080));
  ASSERT_EQ(gfx::Size(1080, 1920), wmpi_->NaturalSize());

  // New natural size triggers new reporter to be created.
  ASSERT_NE(orig_stats_reporter, GetVideoStatsReporter());
  ASSERT_TRUE(GetVideoStatsReporter()->MatchesBucketedNaturalSize(
      gfx::Size(1080, 1920)));

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest, VideoLockedWhenPausedWhenHidden) {
  InitializeWebMediaPlayerImpl();

  // Setting metadata initializes |watch_time_reporter_| used in play().
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();

  OnMetadata(metadata);

  EXPECT_TRUE(IsBackgroundVideoPlaybackAllowed());

  // Backgrounding the player sets the lock.
  BackgroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_FALSE(IsBackgroundVideoPlaybackAllowed());

  // Play without a user gesture doesn't unlock the player.
  Play();
  EXPECT_FALSE(IsBackgroundVideoPlaybackAllowed());

  // With a user gesture it does unlock the player.
  GetWebLocalFrame()->NotifyUserActivation(
      mojom::UserActivationNotificationType::kTest);
  Play();
  EXPECT_TRUE(IsBackgroundVideoPlaybackAllowed());

  // Pause without a user gesture doesn't lock the player.
  GetWebLocalFrame()->ConsumeTransientUserActivation();
  Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  EXPECT_TRUE(IsBackgroundVideoPlaybackAllowed());

  // With a user gesture, pause does lock the player.
  GetWebLocalFrame()->NotifyUserActivation(
      mojom::UserActivationNotificationType::kTest);
  Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  EXPECT_FALSE(IsBackgroundVideoPlaybackAllowed());

  // Foregrounding the player unsets the lock.
  ForegroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_TRUE(IsBackgroundVideoPlaybackAllowed());

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest,
       PageEventsHasNoEffectIfPausedDueToFrameVisibility) {
  // Adding a demuxer and loading a media is necessary to make sure that the
  // pipeline will start and that `WebMediaPlayerImpl::PauseVideoIfNeeded` won't
  // return early.
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  ON_CALL(*demuxer, IsSeekable()).WillByDefault(Return(true));
  InitializeWebMediaPlayerImpl(std::move(demuxer));
  // We need to load a media file to start the pipeline.
  Load(kVideoOnlyTestFile);
  EXPECT_FALSE(IsSuspended());

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, false, true, _)).Times(2);
  OnMetadata(metadata);

  wmpi_->SetShouldPauseWhenFrameIsHidden(true);

  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetSeeking(false);
  Play();
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  EXPECT_CALL(*client_,
              PausePlayback(WebMediaPlayer::PauseReason::kFrameHidden))
      .Times(1);
  BackgroundPlayer(BackgroundBehaviorType::Frame);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_TRUE(IsPausedBecauseFrameHidden());

  EXPECT_CALL(*client_,
              PausePlayback(WebMediaPlayer::PauseReason::kFrameHidden))
      .Times(2);
  BackgroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_TRUE(IsPausedBecauseFrameHidden());

  // Foregrounding the player should not resume playback automatically, but only
  // reset `WebMediaPlayerImpl::visibility_pause_reason_`.
  EXPECT_CALL(*client_, ResumePlayback()).Times(0);
  ForegroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_TRUE(IsPausedBecauseFrameHidden());

  ForegroundPlayer(BackgroundBehaviorType::Frame);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());
}

TEST_F(WebMediaPlayerImplTest, PaintMarksReadBackDisallowedWhenOriginTainted) {
  InitializeWebMediaPlayerImpl();
  auto frame = media::VideoFrame::CreateColorFrame(gfx::Size(16, 16), 76, 84,
                                                   255, base::TimeDelta());
  EXPECT_CALL(*compositor_, GetCurrentFrameOnAnyThread())
      .WillRepeatedly(Return(frame));

  auto paint_and_record = [&]() {
    cc::RecordPaintCanvas record_canvas;
    wmpi_->Paint(&record_canvas, gfx::Rect(16, 16), cc::PaintFlags(),
                 /*acquire_texture_backing=*/false);
    return record_canvas.ReleaseAsRecord();
  };

  ASSERT_FALSE(wmpi_->WouldTaintOrigin());
  EXPECT_FALSE(paint_and_record().has_read_back_disallowed_content());

  SetOriginTainted();
  ASSERT_TRUE(wmpi_->WouldTaintOrigin());
  EXPECT_TRUE(paint_and_record().has_read_back_disallowed_content());
}

TEST_F(WebMediaPlayerImplTest,
       FrameVisibilityEventsHavePrecedenceOverPageEvents) {
  // Adding a demuxer and loading a media is necessary to make sure that the
  // pipeline will start and that `WebMediaPlayerImpl::PauseVideoIfNeeded` won't
  // return early.
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  ON_CALL(*demuxer, IsSeekable()).WillByDefault(Return(true));
  InitializeWebMediaPlayerImpl(std::move(demuxer));
  // We need to load a media file to start the pipeline.
  Load(kVideoOnlyTestFile);
  EXPECT_FALSE(IsSuspended());

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, false, true, _)).Times(2);
  OnMetadata(metadata);

  wmpi_->SetShouldPauseWhenFrameIsHidden(true);

  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetSeeking(false);
  Play();
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  EXPECT_CALL(*client_, PausePlayback(WebMediaPlayer::PauseReason::kPageHidden))
      .Times(1);
  BackgroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_TRUE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  EXPECT_CALL(*client_,
              PausePlayback(WebMediaPlayer::PauseReason::kFrameHidden))
      .Times(2);
  BackgroundPlayer(BackgroundBehaviorType::Frame);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_TRUE(IsPausedBecauseFrameHidden());

  // Foregrounding the player should not resume playback automatically, but only
  // reset `WebMediaPlayerImpl::visibility_pause_reason_`.
  EXPECT_CALL(*client_, ResumePlayback()).Times(0);
  ForegroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_TRUE(IsPausedBecauseFrameHidden());

  ForegroundPlayer(BackgroundBehaviorType::Frame);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());
}

TEST_F(WebMediaPlayerImplTest, PauseMutedVideoWhenPageIsHidden) {
  // Adding a demuxer and loading a media is necessary to make sure that the
  // pipeline will start and that `WebMediaPlayerImpl::PauseVideoIfNeeded` won't
  // return early.
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  ON_CALL(*demuxer, IsSeekable()).WillByDefault(Return(true));
  SetUpMediaSuspend(true);
  InitializeWebMediaPlayerImpl(std::move(demuxer));
  // We need to load a media file to start the pipeline.
  Load(kVideoOnlyTestFile);
  EXPECT_FALSE(IsSuspended());

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, false, true, _)).Times(2);
  OnMetadata(metadata);

  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetSeeking(false);
  Play();
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  EXPECT_CALL(*client_, PausePlayback(WebMediaPlayer::PauseReason::kPageHidden))
      .Times(1);
  BackgroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_TRUE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  // HTMLMediaElement::pause is called when the page is hidden.
  Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  // Showing the page again should not affect the paused state and should not
  // resume playback.
  EXPECT_CALL(*client_, ResumePlayback()).Times(0);
  ForegroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());
}

// When `WebMediaPlayerImpl::should_pause_when_frame_is_hidden` is false, frame
// visibility changes should not affect the playback state.
TEST_F(WebMediaPlayerImplTest, DisabledFlagShouldPauseWhenFrameIsHidden) {
  // Adding a demuxer and loading a media is necessary to make sure that the
  // pipeline will start and that `WebMediaPlayerImpl::PauseVideoIfNeeded` won't
  // return early.
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  ON_CALL(*demuxer, IsSeekable()).WillByDefault(Return(true));
  InitializeWebMediaPlayerImpl(std::move(demuxer));
  // We need to load a media file to start the pipeline.
  Load(kVideoOnlyTestFile);
  EXPECT_FALSE(IsSuspended());

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, false, true, _)).Times(2);
  OnMetadata(metadata);

  wmpi_->SetShouldPauseWhenFrameIsHidden(false);

  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetSeeking(false);
  Play();
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  BackgroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_TRUE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  BackgroundPlayer(BackgroundBehaviorType::Frame);
  EXPECT_TRUE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  ForegroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());

  ForegroundPlayer(BackgroundBehaviorType::Frame);
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsPausedBecauseFrameHidden());
}

TEST_F(WebMediaPlayerImplTest, IsVideoBeingCapturedTracksCanvasReadback) {
  InitializeWebMediaPlayerImpl();
  EXPECT_FALSE(wmpi_->IsVideoBeingCaptured());

  wmpi_->GetCurrentFrameThenUpdate();
  EXPECT_TRUE(wmpi_->IsVideoBeingCaptured());
}

TEST_F(WebMediaPlayerImplTest, NotifiesObserverWhenFrozen) {
  InitializeWebMediaPlayerImpl();
  EXPECT_CALL(mock_observer_, OnFrozen());
  wmpi_->OnFrozen();
}

TEST_F(WebMediaPlayerImplTest, OnFrozenSuspendsPlayback) {
  InitializeWebMediaPlayerImpl();
  ASSERT_FALSE(IsSuspended());
  wmpi_->OnFrozen();
  ASSERT_TRUE(IsSuspended());
}

// Regression test for crbug.com/595851844: calling play() from visibilitychange
// after a hidden video was paused and then frozen happens before OnPageShown().
// Play() must clear `visibility_pause_reason_` so OnPageShown() still calls
// UpdatePlayState() to unsuspend the pipeline once the frozen flag is cleared.
TEST_F(WebMediaPlayerImplTest, PlayBeforeOnPageShownAfterFrozenResumes) {
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  ON_CALL(*demuxer, IsSeekable()).WillByDefault(Return(true));
  SetUpMediaSuspend(true);
  InitializeWebMediaPlayerImpl(std::move(demuxer));
  Load(kVideoOnlyTestFile);
  EXPECT_FALSE(IsSuspended());

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  EXPECT_CALL(delegate_, DidMediaMetadataChange(_, false, true, _))
      .Times(testing::AtLeast(1));
  OnMetadata(metadata);

  SetReadyState(WebMediaPlayer::kReadyStateHaveFutureData);
  SetSeeking(false);
  Play();
  EXPECT_FALSE(wmpi_->Paused());
  EXPECT_FALSE(IsSuspended());
  EXPECT_FALSE(IsPausedBecausePageHidden());

  // Hiding the page pauses the video-only player and suspends the pipeline.
  EXPECT_CALL(*client_, PausePlayback(WebMediaPlayer::PauseReason::kPageHidden))
      .WillOnce([this](WebMediaPlayer::PauseReason reason) { Pause(reason); });
  BackgroundPlayer(BackgroundBehaviorType::Page);
  EXPECT_TRUE(wmpi_->Paused());
  EXPECT_TRUE(IsPausedBecausePageHidden());
  EXPECT_TRUE(IsSuspended());

  // Freezing the hidden page sets `was_suspended_for_frame_closed_or_frozen_`.
  wmpi_->OnFrozen();
  EXPECT_TRUE(IsSuspended());
  EXPECT_TRUE(IsPausedBecausePageHidden());

  // When returning to foreground, Page::SetVisibilityState() updates visibility
  // and dispatches visibilitychange before
  // WebViewObserver::OnPageVisibilityChanged notifies
  // WebMediaPlayerImpl::OnPageShown(). Calling Play() in that window cannot
  // unsuspend the pipeline yet because the frozen flag is still set.
  delegate_.SetPageHiddenForTesting(false);
  Play();
  EXPECT_FALSE(wmpi_->Paused());
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_TRUE(IsSuspended());

  // OnPageShown() clears the frozen flag and must resume the pipeline instead
  // of calling ResumePlayback() and returning before UpdatePlayState().
  base::RunLoop loop;
  EXPECT_CALL(*compositor_, SetIsPageVisible(true))
      .WillOnce(RunClosure(loop.QuitClosure()));
  EXPECT_CALL(*client_, ResumePlayback()).Times(0);
  wmpi_->OnPageShown();
  loop.Run();
  testing::Mock::VerifyAndClearExpectations(compositor_);

  EXPECT_FALSE(wmpi_->Paused());
  EXPECT_FALSE(IsPausedBecausePageHidden());
  EXPECT_FALSE(IsSuspended());
}

// Verifies that an infinite duration doesn't muck up GetCurrentTimeInternal.
TEST_F(WebMediaPlayerImplTest, InfiniteDuration) {
  InitializeWebMediaPlayerImpl();
  SetDuration(media::kInfiniteDuration);

  // Send metadata so we have a watch time reporter created.
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config = TestVideoConfig::Normal();
  metadata.has_audio = true;
  metadata.audio_decoder_config = TestAudioConfig::Normal();
  metadata.natural_size = gfx::Size(400, 400);

  OnMetadata(metadata);

  EXPECT_EQ(std::numeric_limits<double>::infinity(), wmpi_->Duration());
  EXPECT_EQ(0, wmpi_->CurrentTime());
  EXPECT_EQ(base::TimeDelta(), GetCurrentTimeInternal());

  SetEnded(true);
  EXPECT_EQ(0, wmpi_->CurrentTime());
  EXPECT_EQ(base::TimeDelta(), GetCurrentTimeInternal());

  // Pause should not pick up infinity for the current time.
  wmpi_->Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  EXPECT_EQ(0, wmpi_->CurrentTime());
  EXPECT_EQ(base::TimeDelta(), GetCurrentTimeInternal());

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest, SetContentsLayerGetsWebLayerFromBridge) {
  InitializeWebMediaPlayerImpl();

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.video_decoder_config =
      TestVideoConfig::NormalRotated(media::VIDEO_ROTATION_90);
  metadata.natural_size = gfx::Size(320, 240);

  EXPECT_CALL(*client_, SetCcLayer(_)).Times(0);
  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*surface_layer_bridge_ptr_, GetSurfaceId())
      .WillOnce(ReturnRef(surface_id_));
  EXPECT_CALL(*surface_layer_bridge_ptr_, SetContentsOpaque(false));
  EXPECT_CALL(*compositor_, EnableSubmission(_, _, _));

  // We only call the callback to create the bridge in OnMetadata, so we need
  // to call it.
  OnMetadata(metadata);

  scoped_refptr<cc::Layer> layer = cc::Layer::Create();

  EXPECT_CALL(*surface_layer_bridge_ptr_, GetCcLayer())
      .WillRepeatedly(Return(layer.get()));
  EXPECT_CALL(*client_, SetCcLayer(Eq(layer.get())));
  EXPECT_CALL(*surface_layer_bridge_ptr_, SetContentsOpaque(false));
  wmpi_->RegisterContentsLayer(layer.get());

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest, PlaybackRateChangeMediaLogs) {
  InitializeWebMediaPlayerImpl();

  {
    InSequence s;

    // Expect precisely one rate change log from this test case.
    EXPECT_MEDIA_LOG_ON(*media_log_, PlaybackRateChanged("0", "0.8"));
    EXPECT_MEDIA_LOG_ON(*media_log_, WmpiDestroyed());

    wmpi_->SetRate(0.0);  // No change from initial rate, so no log.
    wmpi_->SetRate(0.8);  // This should log change from 0 -> 0.8
    wmpi_->SetRate(0.8);  // No change from previous rate, so no log.
  }
}

// Tests that updating the surface id calls OnPictureInPictureStateChange.
TEST_F(WebMediaPlayerImplTest, PictureInPictureStateChange) {
  InitializeWebMediaPlayerImpl();

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*surface_layer_bridge_ptr_, GetSurfaceId())
      .WillRepeatedly(ReturnRef(surface_id_));
  EXPECT_CALL(*compositor_, EnableSubmission(_, _, _));
  EXPECT_CALL(*surface_layer_bridge_ptr_, SetContentsOpaque(false));

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  OnMetadata(metadata);

  EXPECT_CALL(*client_, GetDisplayType())
      .WillRepeatedly(
          Return(WebMediaPlayer::DisplayType::kVideoPictureInPicture));
  EXPECT_CALL(*client_, OnPictureInPictureStateChange()).Times(1);

  wmpi_->OnSurfaceIdUpdated(surface_id_);

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

// Test that OnPictureInPictureStateChange is not called for audio elements.
// This test explicitly sets display type to picture in picture, for an audio
// element, for testing purposes only (See crbug.com/40251587 for reference).
TEST_F(WebMediaPlayerImplTest, OnPictureInPictureStateChangeNotCalled) {
  InitializeWebMediaPlayerImpl();

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*surface_layer_bridge_ptr_, GetSurfaceId())
      .WillRepeatedly(ReturnRef(surface_id_));
  EXPECT_CALL(*compositor_, EnableSubmission(_, _, _));
  EXPECT_CALL(*surface_layer_bridge_ptr_, SetContentsOpaque(false));

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  metadata.has_audio = true;
  OnMetadata(metadata);

  EXPECT_CALL(*client_, IsAudioElement()).WillOnce(Return(true));
  EXPECT_CALL(*client_, GetDisplayType())
      .WillRepeatedly(
          Return(WebMediaPlayer::DisplayType::kVideoPictureInPicture));
  EXPECT_CALL(*client_, OnPictureInPictureStateChange()).Times(0);

  wmpi_->OnSurfaceIdUpdated(surface_id_);

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest, DisplayTypeChange) {
  InitializeWebMediaPlayerImpl();

  scoped_refptr<cc::Layer> layer = cc::Layer::Create();

  EXPECT_CALL(*surface_layer_bridge_ptr_, CreateSurfaceLayer());
  EXPECT_CALL(*surface_layer_bridge_ptr_, GetSurfaceId())
      .WillRepeatedly(ReturnRef(surface_id_));
  EXPECT_CALL(*compositor_, EnableSubmission(_, _, _));
  EXPECT_CALL(*surface_layer_bridge_ptr_, SetContentsOpaque(false));
  EXPECT_CALL(*surface_layer_bridge_ptr_, GetCcLayer())
      .WillRepeatedly(Return(layer.get()));

  media::PipelineMetadata metadata;
  metadata.has_video = true;
  OnMetadata(metadata);

  // When entering PIP mode the CC layer is set to null so we are not
  // compositing the video in the original window.
  EXPECT_CALL(*client_, IsInAutoPIP()).WillOnce(Return(false));
  EXPECT_CALL(*client_, SetCcLayer(nullptr));
  wmpi_->OnDisplayTypeChanged(
      WebMediaPlayer::DisplayType::kVideoPictureInPicture);

  // When switching back to the inline mode the CC layer is set back to the
  // bridge CC layer.
  EXPECT_CALL(*client_, SetCcLayer(testing::NotNull()));
  wmpi_->OnDisplayTypeChanged(WebMediaPlayer::DisplayType::kInline);

  // When in persistent state (e.g. auto-pip), video is not playing in the
  // regular Picture-in-Picture mode. Don't set the CC layer to null.
  EXPECT_CALL(*client_, IsInAutoPIP()).WillOnce(Return(true));
  EXPECT_CALL(*client_, SetCcLayer(_)).Times(0);
  wmpi_->OnDisplayTypeChanged(
      WebMediaPlayer::DisplayType::kVideoPictureInPicture);

  // When switching back to fullscreen mode the CC layer is set back to the
  // bridge CC layer.
  EXPECT_CALL(*client_, SetCcLayer(testing::NotNull()));
  wmpi_->OnDisplayTypeChanged(WebMediaPlayer::DisplayType::kFullscreen);

  EXPECT_CALL(*surface_layer_bridge_ptr_, ClearObserver());
}

TEST_F(WebMediaPlayerImplTest, RegisterFrameSinkHierarchy) {
  InitializeWebMediaPlayerImpl();
  media::PipelineMetadata metadata;
  metadata.has_video = true;
  OnMetadata(metadata);

  EXPECT_CALL(*surface_layer_bridge_ptr_, RegisterFrameSinkHierarchy());
  wmpi_->RegisterFrameSinkHierarchy();

  EXPECT_CALL(*surface_layer_bridge_ptr_, UnregisterFrameSinkHierarchy());
  wmpi_->UnregisterFrameSinkHierarchy();
}

TEST_F(WebMediaPlayerImplTest, OnProgressClearsStale) {
  InitializeWebMediaPlayerImpl();
  SetMetadata(true, true);

  for (auto rs = WebMediaPlayer::kReadyStateHaveNothing;
       rs <= WebMediaPlayer::kReadyStateHaveEnoughData;
       rs = static_cast<WebMediaPlayer::ReadyState>(static_cast<int>(rs) + 1)) {
    SetReadyState(rs);
    delegate_.SetStaleForTesting(true);
    OnProgress();
    EXPECT_EQ(delegate_.IsStale(delegate_.player_id()),
              rs >= WebMediaPlayer::kReadyStateHaveFutureData);
  }
}

TEST_F(WebMediaPlayerImplTest, MemDumpProvidersRegistration) {
  auto* dump_manager = base::trace_event::MemoryDumpManager::GetInstance();
  InitializeWebMediaPlayerImpl();

  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);
  auto* main_dumper = GetMainThreadMemDumper();
  EXPECT_TRUE(dump_manager->IsDumpProviderRegisteredForTesting(main_dumper));
  LoadAndWaitForCurrentData(kVideoAudioTestFile);

  auto* media_dumper = GetMediaThreadMemDumper();
  EXPECT_TRUE(dump_manager->IsDumpProviderRegisteredForTesting(media_dumper));
  CycleThreads();

  wmpi_->Shutdown();
  wmpi_.reset();
  CycleThreads();

  EXPECT_FALSE(dump_manager->IsDumpProviderRegisteredForTesting(main_dumper));
  EXPECT_FALSE(dump_manager->IsDumpProviderRegisteredForTesting(media_dumper));
}

TEST_F(WebMediaPlayerImplTest, MemDumpReporting) {
  InitializeWebMediaPlayerImpl();

  wmpi_->SetPreload(WebMediaPlayer::kPreloadAuto);
  LoadAndWaitForCurrentData(kVideoAudioTestFile);

  CycleThreads();

  base::trace_event::MemoryDumpRequestArgs args = {
      1 /* dump_guid*/, base::trace_event::MemoryDumpType::kExplicitlyTriggered,
      base::trace_event::MemoryDumpLevelOfDetail::kDetailed};

  auto id = media::GetNextMediaPlayerLoggingID().value() - 1;
  int dump_count = 0;

  auto on_memory_dump_done = base::BindLambdaForTesting(
      [&](base::trace_event::ProcessMemoryDumpOutcome outcome,
          uint64_t dump_guid,
          std::unique_ptr<base::trace_event::ProcessMemoryDump> pmd) {
        ASSERT_EQ(base::trace_event::ProcessMemoryDumpOutcome::kSuccess,
                  outcome);
        const auto& dumps = pmd->allocator_dumps();

        std::vector<const char*> allocations = {"audio", "video", "data_source",
                                                "demuxer"};

        for (const char* name : allocations) {
          auto it = dumps.find(base::StringPrintf(
              "media/webmediaplayer/%s/player_0x%x", name, id));
          ASSERT_NE(dumps.end(), it) << name;
          ASSERT_GT(it->second->GetSizeInternal(), 0u) << name;
        }

        auto it = dumps.find(
            base::StringPrintf("media/webmediaplayer/player_0x%x", id));
        ASSERT_NE(dumps.end(), it);
        auto* player_dump = it->second.get();
        const auto& entries = player_dump->entries();

        ASSERT_TRUE(std::ranges::any_of(entries, [](const auto& e) {
          auto* name = base::trace_event::MemoryAllocatorDump::kNameObjectCount;
          return e.name == name && e.value_uint64 == 1;
        }));

        if (args.level_of_detail ==
            base::trace_event::MemoryDumpLevelOfDetail::kDetailed) {
          ASSERT_TRUE(std::ranges::any_of(entries, [](const auto& e) {
            return e.name == "player_state" && !e.value_string.empty();
          }));
        }
        dump_count++;
      });

  auto* dump_manager = base::trace_event::MemoryDumpManager::GetInstance();

  dump_manager->CreateProcessDump(args, on_memory_dump_done);

  args.level_of_detail =
      base::trace_event::MemoryDumpLevelOfDetail::kBackground;
  args.dump_guid++;
  dump_manager->CreateProcessDump(args, on_memory_dump_done);

  args.level_of_detail = base::trace_event::MemoryDumpLevelOfDetail::kLight;
  args.dump_guid++;
  dump_manager->CreateProcessDump(args, on_memory_dump_done);

  CycleThreads();
  EXPECT_EQ(dump_count, 3);
}

// Verify that a demuxer override is used when specified.
// TODO(crbug.com/40131757): This test is flaky.
TEST_F(WebMediaPlayerImplTest, DISABLED_DemuxerOverride) {
  std::unique_ptr<media::MockDemuxer> demuxer =
      std::make_unique<NiceMock<media::MockDemuxer>>();
  StrictMock<media::MockDemuxerStream> stream(media::DemuxerStream::AUDIO);
  stream.set_audio_decoder_config(TestAudioConfig::Normal());
  auto streams = demuxer->GetAllStreams();
  streams.push_back(&stream);

  EXPECT_CALL(stream, SupportsConfigChanges()).WillRepeatedly(Return(false));

  EXPECT_CALL(*demuxer.get(), OnInitialize(_, _))
      .WillOnce(RunOnceCallback<1>(media::PIPELINE_OK));
  EXPECT_CALL(*demuxer.get(), GetAllStreams()).WillRepeatedly(Return(streams));
  // Called when WebMediaPlayerImpl is destroyed.
  EXPECT_CALL(*demuxer.get(), Stop());

  InitializeWebMediaPlayerImpl(std::move(demuxer));

  EXPECT_FALSE(IsSuspended());
  wmpi_->Load(WebMediaPlayer::kLoadTypeURL,
              WebMediaPlayerSource(WebURL(KURL("data://test"))),
              WebMediaPlayer::kCorsModeUnspecified,
              /*is_cache_disabled=*/false);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(IsSuspended());
}

TEST_F(WebMediaPlayerImplTest, DominantPlayersAreNotCleanedUp) {
  InitializeWebMediaPlayerImpl();
  wmpi_->BecameDominantVisibleContent(true);
  EXPECT_FALSE(delegate_.ExpireForTesting());
}

TEST_F(WebMediaPlayerImplTest, FullscreenPlayersAreNotCleanedUp) {
  InitializeWebMediaPlayerImpl();
  wmpi_->SetIsEffectivelyFullscreen(
      WebFullscreenVideoStatus::kFullscreenAndPictureInPictureEnabled);
  EXPECT_FALSE(delegate_.ExpireForTesting());
}

#if BUILDFLAG(ENABLE_HLS_DEMUXER)
TEST_F(WebMediaPlayerImplTest, GetUrlDataRequiresCorsOnlyWhenRequested) {
  InitializeWebMediaPlayerImpl();
  const GURL manifest_url("https://cross-origin.example/manifest.m3u8");
  const GURL segment_url("https://cross-origin.example/segment.ts");

  auto manifest_url_data =
      GetUrlDataForCorsMode(WebMediaPlayer::kCorsModeUnspecified, manifest_url,
                            media::DataSource::CorsMode::kRequireCors);
  ASSERT_TRUE(manifest_url_data);
  EXPECT_EQ(manifest_url_data->cors_mode(), UrlData::CORS_ANONYMOUS);

  auto segment_url_data =
      GetUrlDataForCorsMode(WebMediaPlayer::kCorsModeUnspecified, segment_url,
                            media::DataSource::CorsMode::kDefault);
  ASSERT_TRUE(segment_url_data);
  EXPECT_EQ(segment_url_data->cors_mode(), UrlData::CORS_UNSPECIFIED);

  auto credentialed_url_data = GetUrlDataForCorsMode(
      WebMediaPlayer::kCorsModeUseCredentials, manifest_url,
      media::DataSource::CorsMode::kRequireCors);
  ASSERT_TRUE(credentialed_url_data);
  EXPECT_EQ(credentialed_url_data->cors_mode(), UrlData::CORS_USE_CREDENTIALS);

  auto anonymous_url_data =
      GetUrlDataForCorsMode(WebMediaPlayer::kCorsModeAnonymous, segment_url,
                            media::DataSource::CorsMode::kDefault);
  ASSERT_TRUE(anonymous_url_data);
  EXPECT_EQ(anonymous_url_data->cors_mode(), UrlData::CORS_ANONYMOUS);
}

TEST_F(WebMediaPlayerImplTest, GetUrlDataPropagatesFrameOriginPolicy) {
  InitializeWebMediaPlayerImpl();
  const GURL url("https://cross-origin.example/resource.m3u8");

  auto allow =
      GetUrlDataForCorsMode(WebMediaPlayer::kCorsModeUnspecified, url,
                            media::DataSource::CorsMode::kDefault,
                            media::DataSource::FrameOriginPolicy::kAllow);
  ASSERT_TRUE(allow);
  EXPECT_EQ(allow->frame_origin_policy(),
            media::DataSource::FrameOriginPolicy::kAllow);

  auto block_redirects = GetUrlDataForCorsMode(
      WebMediaPlayer::kCorsModeUnspecified, url,
      media::DataSource::CorsMode::kRequireCors,
      media::DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  ASSERT_TRUE(block_redirects);
  EXPECT_EQ(block_redirects->frame_origin_policy(),
            media::DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);

  auto block =
      GetUrlDataForCorsMode(WebMediaPlayer::kCorsModeUnspecified, url,
                            media::DataSource::CorsMode::kDefault,
                            media::DataSource::FrameOriginPolicy::kBlock);
  ASSERT_TRUE(block);
  EXPECT_EQ(block->frame_origin_policy(),
            media::DataSource::FrameOriginPolicy::kBlock);
}
#endif

TEST_F(WebMediaPlayerImplTest, PlaybackEventsRecorderTimerMatchesBoundState) {
  InitializeWebMediaPlayerImpl();
#if BUILDFLAG(ENABLE_CAST_RECEIVER) && \
    (BUILDFLAG(IS_FUCHSIA) || BUILDFLAG(IS_ANDROID))
  EXPECT_TRUE(IsPlaybackEventsRecorderBound());
#else
  EXPECT_FALSE(IsPlaybackEventsRecorderBound());
#endif

  LoadAndWaitForReadyState(kVideoOnlyTestFile,
                           WebMediaPlayer::kReadyStateHaveFutureData);
  EXPECT_FALSE(IsPlaybackEventsRecorderTimerRunning());

  if (!IsPlaybackEventsRecorderBound()) {
    Play();
    EXPECT_FALSE(IsPlaybackEventsRecorderTimerRunning());
    Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  }

  auto receiver = BindPlaybackEventsRecorder();
  Play();
  EXPECT_TRUE(IsPlaybackEventsRecorderTimerRunning());

  Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  EXPECT_FALSE(IsPlaybackEventsRecorderTimerRunning());

  Play();
  EXPECT_TRUE(IsPlaybackEventsRecorderTimerRunning());

  receiver.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !IsPlaybackEventsRecorderTimerRunning(); }));
  EXPECT_FALSE(IsPlaybackEventsRecorderBound());

  Pause(WebMediaPlayer::PauseReason::kPauseCalled);
  Play();
  EXPECT_FALSE(IsPlaybackEventsRecorderTimerRunning());
}

class WebMediaPlayerImplBackgroundBehaviorTest
    : public WebMediaPlayerImplTest,
      public WebAudioSourceProviderClient,
      public ::testing::WithParamInterface<
          std::tuple<bool, int, int, bool, bool, bool, bool, bool, bool>> {
 public:
  // Indices of the tuple parameters.
  static const int kIsMediaSuspendEnabled = 0;
  static const int kDurationSec = 1;
  static const int kAverageKeyframeDistanceSec = 2;
  static const int kIsResumeBackgroundVideoEnabled = 3;
  static const int kIsPictureInPictureEnabled = 4;
  static const int kIsBackgroundVideoPlaybackEnabled = 5;
  static const int kIsVideoBeingCaptured = 6;
  // If true, the player's page is hidden. Otherwise, the player's frame is
  // hidden.
  static const int kShouldHidePage = 7;
  static const int kShouldPauseWhenFrameIsHidden = 8;

  void SetUp() override {
    WebMediaPlayerImplTest::SetUp();
    SetUpMediaSuspend(IsMediaSuspendOn());
    SetUpBackgroundVideoPlayback(IsBackgroundVideoPlaybackEnabled());

    std::string enabled_features;
    std::string disabled_features;

    if (IsResumeBackgroundVideoEnabled()) {
      if (!enabled_features.empty())
        enabled_features += ",";
      enabled_features += media::kResumeBackgroundVideo.name;
    } else {
      if (!disabled_features.empty())
        disabled_features += ",";
      disabled_features += media::kResumeBackgroundVideo.name;
    }

    feature_list_.InitFromCommandLine(enabled_features, disabled_features);

    if (std::get<kShouldHidePage>(GetParam())) {
      background_type_ = BackgroundBehaviorType::Page;
    } else {
      background_type_ = BackgroundBehaviorType::Frame;
    }

    InitializeWebMediaPlayerImpl();

    // MSE or SRC doesn't matter since we artificially inject pipeline stats.
    SetLoadType(WebMediaPlayer::kLoadTypeURL);

    SetVideoKeyframeDistanceAverage(
        base::Seconds(GetAverageKeyframeDistanceSec()));
    SetDuration(base::Seconds(GetDurationSec()));

    if (IsPictureInPictureOn()) {
      SetPiPExpectations();
      wmpi_->OnSurfaceIdUpdated(surface_id_);
    }

    if (IsVideoBeingCaptured())
      wmpi_->GetCurrentFrameThenUpdate();

    wmpi_->SetShouldPauseWhenFrameIsHidden(GetShouldPauseWhenFrameIsHidden());

    BackgroundPlayer(background_type_);
  }

  void SetVideoKeyframeDistanceAverage(base::TimeDelta value) {
    media::PipelineStatistics statistics;
    statistics.video_keyframe_distance_average = value;
    wmpi_->SetPipelineStatisticsForTest(statistics);
  }

  void SetPiPExpectations() {
    if (!IsPictureInPictureOn())
      return;
    EXPECT_CALL(*client_, GetDisplayType())
        .WillRepeatedly(
            Return(WebMediaPlayer::DisplayType::kVideoPictureInPicture));
  }

  bool IsMediaSuspendOn() {
    return std::get<kIsMediaSuspendEnabled>(GetParam());
  }

  bool IsResumeBackgroundVideoEnabled() {
    return std::get<kIsResumeBackgroundVideoEnabled>(GetParam());
  }

  bool IsPictureInPictureOn() {
    return std::get<kIsPictureInPictureEnabled>(GetParam());
  }

  bool IsBackgroundVideoPlaybackEnabled() {
    return std::get<kIsBackgroundVideoPlaybackEnabled>(GetParam());
  }

  bool IsVideoBeingCaptured() {
    return std::get<kIsVideoBeingCaptured>(GetParam());
  }

  bool GetShouldPauseWhenFrameIsHidden() const {
    return std::get<kShouldPauseWhenFrameIsHidden>(GetParam());
  }

  int GetDurationSec() const { return std::get<kDurationSec>(GetParam()); }

  int GetAverageKeyframeDistanceSec() const {
    return std::get<kAverageKeyframeDistanceSec>(GetParam());
  }

  int GetMaxKeyframeDistanceSec() const {
    return WebMediaPlayerImpl::kMaxKeyframeDistanceToDisableBackgroundVideo
        .InSeconds();
  }

  bool ShouldDisableVideoWhenHidden() const {
    return wmpi_->ShouldDisableVideoWhenHidden();
  }

  bool ShouldPausePlaybackWhenHidden() const {
    return wmpi_->ShouldPausePlaybackWhenHidden();
  }

  void SetVolume(double volume) { wmpi_->SetVolume(volume); }

  // We should pause media playback if the media-playback-while-not-visible
  // permission policy is not enabled and the player's frame is hidden.
  bool IsFrameHiddenAndShouldPauseWhenHidden() const {
    return background_type_ == BackgroundBehaviorType::Frame &&
           GetShouldPauseWhenFrameIsHidden();
  }

  std::string PrintValues() {
    std::stringstream stream;
    stream << "is_media_suspend_enabled=" << IsMediaSuspendOn()
           << ", duration_sec=" << GetDurationSec()
           << ", average_keyframe_distance_sec="
           << GetAverageKeyframeDistanceSec()
           << ", is_resume_background_video_enabled="
           << IsResumeBackgroundVideoEnabled()
           << ", is_picture_in_picture=" << IsPictureInPictureOn()
           << ", is_background_video_playback_enabled="
           << IsBackgroundVideoPlaybackEnabled()
           << ", is_video_being_captured=" << IsVideoBeingCaptured()
           << ", should_pause_when_frame_is_hidden="
           << GetShouldPauseWhenFrameIsHidden() << ", should_hide_page="
           << (background_type_ == BackgroundBehaviorType::Page);
    return stream.str();
  }

  MOCK_METHOD2(SetFormat, void(uint32_t numberOfChannels, float sampleRate));

 protected:
  BackgroundBehaviorType background_type_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(WebMediaPlayerImplBackgroundBehaviorTest, AudioOnly_Remute) {
  // This flag should be default-enabled, but enable it here just to be sure.
  base::test::ScopedFeatureList scoped_background_audio_flag{
      media::kPauseMutedBackgroundAudio};
  SCOPED_TRACE(testing::Message() << PrintValues());
  // Audio only players should pause when entering the background,
  // even if they're initially unmuted.
  EXPECT_CALL(*client_, WasAlwaysMuted())
      .WillOnce(Return(true))
      .WillRepeatedly(Return(false));
  SetMetadata(true, false);
  // Initially, we've never produced audible audio, so we should always pause.
  EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  // Next, unmute.
  SetVolume(1.);
  // We should now never pause unless we should.
  if (IsFrameHiddenAndShouldPauseWhenHidden()) {
    EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
    return;
  }
  // In all other cases, we should not be pausing right now.
  EXPECT_FALSE(ShouldPausePlaybackWhenHidden());
  // We now mute, we should now pause again.
  SetVolume(0.);
  EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
}

TEST_P(WebMediaPlayerImplBackgroundBehaviorTest,
       AudioVideo_MutedWithoutMediaSuspend) {
  base::test::ScopedFeatureList scoped_background_audio_flag{
      media::kPauseMutedBackgroundAudio};
  SCOPED_TRACE(testing::Message() << PrintValues());
  EXPECT_CALL(*client_, WasAlwaysMuted())
      .WillOnce(Return(true))
      .WillRepeatedly(Return(false));
  SetMetadata(true, true);
  SetVolume(0.0);
  // When IsMediaSuspendOn() is false (e.g., desktop or Android large form
  // factor), kPauseMutedBackgroundAudio should not pause muted audio+video
  // playback if background video playback is enabled.
  if (!IsMediaSuspendOn() && IsBackgroundVideoPlaybackEnabled() &&
      !IsFrameHiddenAndShouldPauseWhenHidden()) {
    EXPECT_FALSE(ShouldPausePlaybackWhenHidden());
  }
}

TEST_P(WebMediaPlayerImplBackgroundBehaviorTest, AudioOnly) {
  SCOPED_TRACE(testing::Message() << PrintValues());
  // Audio only players should pause if they are muted and not captured.
  EXPECT_CALL(*client_, WasAlwaysMuted()).WillRepeatedly(Return(true));
  SetMetadata(true, false);
  EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  EXPECT_FALSE(ShouldDisableVideoWhenHidden());

  auto provider = wmpi_->GetAudioSourceProvider();
  provider->SetClient(this);
  if (IsFrameHiddenAndShouldPauseWhenHidden()) {
    EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  } else {
    EXPECT_FALSE(ShouldPausePlaybackWhenHidden());
  }
  EXPECT_FALSE(ShouldDisableVideoWhenHidden());

  provider->SetClient(nullptr);
  EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  EXPECT_FALSE(ShouldDisableVideoWhenHidden());

  provider->SetCopyAudioCallback(base::DoNothing());
  if (IsFrameHiddenAndShouldPauseWhenHidden()) {
    EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  } else {
    EXPECT_FALSE(ShouldPausePlaybackWhenHidden());
  }
  EXPECT_FALSE(ShouldDisableVideoWhenHidden());

  provider->ClearCopyAudioCallback();
  EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  EXPECT_FALSE(ShouldDisableVideoWhenHidden());

  testing::Mock::VerifyAndClearExpectations(client_.Get());
  SetPiPExpectations();

  if (IsFrameHiddenAndShouldPauseWhenHidden()) {
    EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  } else {
    EXPECT_FALSE(ShouldPausePlaybackWhenHidden());
  }
  EXPECT_FALSE(ShouldDisableVideoWhenHidden());
}

TEST_P(WebMediaPlayerImplBackgroundBehaviorTest, VideoOnly) {
  SCOPED_TRACE(testing::Message() << PrintValues());

  // Video only -- setting muted should do nothing.
  EXPECT_CALL(*client_, WasAlwaysMuted()).WillRepeatedly(Return(true));
  SetMetadata(false, true);

  // Never disable video track for a video only stream.
  EXPECT_FALSE(ShouldDisableVideoWhenHidden());

  // There's no optimization criteria for video only in Picture-in-Picture.
  bool matches_requirements =
      !IsPictureInPictureOn() && !IsVideoBeingCaptured();

  if (IsFrameHiddenAndShouldPauseWhenHidden()) {
    EXPECT_TRUE(ShouldPausePlaybackWhenHidden());
  } else {
    // Video is always paused when suspension is on and only if matches the
    // optimization criteria if the optimization is on.
    bool should_pause = (!IsBackgroundVideoPlaybackEnabled() ||
                         IsMediaSuspendOn() || matches_requirements) &&
                        !IsPictureInPictureOn();
    EXPECT_EQ(should_pause, ShouldPausePlaybackWhenHidden());
  }
}

TEST_P(WebMediaPlayerImplBackgroundBehaviorTest, AudioVideo) {
  SCOPED_TRACE(testing::Message() << PrintValues());

  bool always_pause =
      (!IsBackgroundVideoPlaybackEnabled() ||
       (IsMediaSuspendOn() && IsResumeBackgroundVideoEnabled())) &&
      !IsPictureInPictureOn();

  bool should_pause = !IsPictureInPictureOn() &&
                      (!IsBackgroundVideoPlaybackEnabled() ||
                       IsMediaSuspendOn() || !IsVideoBeingCaptured());

  if (IsFrameHiddenAndShouldPauseWhenHidden()) {
    always_pause = true;
    should_pause = true;
  }

  EXPECT_CALL(*client_, WasAlwaysMuted()).WillRepeatedly(Return(true));
  SetMetadata(true, true);
  EXPECT_EQ(should_pause, ShouldPausePlaybackWhenHidden());

  auto provider = wmpi_->GetAudioSourceProvider();
  provider->SetClient(this);
  EXPECT_EQ(always_pause, ShouldPausePlaybackWhenHidden());

  provider->SetClient(nullptr);
  EXPECT_EQ(should_pause, ShouldPausePlaybackWhenHidden());

  provider->SetCopyAudioCallback(base::DoNothing());
  EXPECT_EQ(always_pause, ShouldPausePlaybackWhenHidden());

  provider->ClearCopyAudioCallback();
  EXPECT_EQ(should_pause, ShouldPausePlaybackWhenHidden());

  testing::Mock::VerifyAndClearExpectations(client_.Get());
  SetPiPExpectations();

  // Only pause audible videos if both media suspend and resume background
  // videos is on and background video playback is disabled. Background video
  // playback is enabled by default. Both media suspend and resume background
  // videos are on by default on Android and off on desktop.
  EXPECT_EQ(always_pause, ShouldPausePlaybackWhenHidden());

  // Optimization requirements are the same for all platforms.
  bool matches_requirements =
      !IsPictureInPictureOn() && !IsVideoBeingCaptured() &&
      ((GetDurationSec() < GetMaxKeyframeDistanceSec()) ||
       (GetAverageKeyframeDistanceSec() < GetMaxKeyframeDistanceSec()));

  EXPECT_EQ(matches_requirements, ShouldDisableVideoWhenHidden());

  if (!matches_requirements || !ShouldDisableVideoWhenHidden() ||
      IsMediaSuspendOn()) {
    return;
  }

  ForegroundPlayer(background_type_);
  EXPECT_FALSE(IsVideoTrackDisabled());
  EXPECT_FALSE(IsDisableVideoTrackPending());

  // Should start background disable timer in case we need to pause media
  // playback, but not disable immediately.
  BackgroundPlayer(background_type_);
  switch (background_type_) {
    case BackgroundBehaviorType::Page:
      if (ShouldPausePlaybackWhenHidden()) {
        EXPECT_FALSE(IsVideoTrackDisabled());
        EXPECT_FALSE(IsDisableVideoTrackPending());
      } else {
        // Testing IsVideoTrackDisabled() leads to flakiness even though there
        // should be a 10 minutes delay until it happens. Given that it doesn't
        // provides much of a benefit at the moment, this is being ignored.
        EXPECT_TRUE(IsDisableVideoTrackPending());
      }
      break;
    case BackgroundBehaviorType::Frame:
      if (!IsFrameHiddenAndShouldPauseWhenHidden()) {
        // Nothing should happen if the frame is not hidden or if the
        // media-playback-while-not-visible permission policy is enabled.
        EXPECT_FALSE(IsVideoTrackDisabled());
        EXPECT_FALSE(IsDisableVideoTrackPending());
      } else {
        // Ignore IsVideoTrackDisabled() for the same reason as above.
        EXPECT_FALSE(IsDisableVideoTrackPending());
      }
      break;
  }
}

INSTANTIATE_TEST_SUITE_P(
    BackgroundBehaviorTestInstances,
    WebMediaPlayerImplBackgroundBehaviorTest,
    ::testing::Combine(
        ::testing::Bool(),
        ::testing::Values(
            WebMediaPlayerImpl::kMaxKeyframeDistanceToDisableBackgroundVideo
                    .InSeconds() -
                1,
            300),
        ::testing::Values(
            WebMediaPlayerImpl::kMaxKeyframeDistanceToDisableBackgroundVideo
                    .InSeconds() -
                1,
            100),
        ::testing::Bool(),
        ::testing::Bool(),
        ::testing::Bool(),
        ::testing::Bool(),
        ::testing::Bool(),
        ::testing::Bool()));

}  // namespace blink
