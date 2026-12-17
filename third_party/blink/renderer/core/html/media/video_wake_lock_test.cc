// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/media/video_wake_lock.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/unguessable_token.h"
#include "cc/layers/layer.h"
#include "media/mojo/mojom/media_player.mojom-blink.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom-blink.h"
#include "third_party/blink/public/mojom/picture_in_picture/picture_in_picture.mojom-blink.h"
#include "third_party/blink/public/mojom/wake_lock/wake_lock.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/web/web_view_client.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/picture_in_picture_controller.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_test_helper.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/testing/wait_for_event.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/media/media_player_client.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"
#include "third_party/blink/renderer/platform/testing/empty_web_media_player.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

constexpr gfx::Size kWindowSize(800, 600);
constexpr gfx::Size kNormalVideoSize(640, 480);
constexpr gfx::Size kSmallVideoSize(320, 240);  // Too small to take wake lock.

// The VideoWakeLockPictureInPictureSession implements a PictureInPicture
// session in the same process as the test and guarantees that the callbacks are
// called in order for the events to be fired.
class VideoWakeLockPictureInPictureSession final
    : public mojom::blink::PictureInPictureSession {
 public:
  explicit VideoWakeLockPictureInPictureSession(
      mojo::PendingReceiver<mojom::blink::PictureInPictureSession> receiver)
      : receiver_(this, std::move(receiver)) {}
  ~VideoWakeLockPictureInPictureSession() override = default;

  void Stop(StopCallback callback) override { std::move(callback).Run(); }
  void Update(uint32_t player_id,
              mojo::PendingAssociatedRemote<media::mojom::blink::MediaPlayer>
                  player_remote,
              const viz::SurfaceId&,
              const gfx::Size&,
              bool show_play_pause_button) override {}
  void UpdateMediaPosition(
      media_session::mojom::blink::MediaPositionPtr) override {}

 private:
  mojo::Receiver<mojom::blink::PictureInPictureSession> receiver_;
};

// The VideoWakeLockPictureInPictureService implements the PictureInPicture
// service in the same process as the test and guarantees that the callbacks are
// called in order for the events to be fired.
class VideoWakeLockPictureInPictureService final
    : public mojom::blink::PictureInPictureService {
 public:
  VideoWakeLockPictureInPictureService() : receiver_(this) {}
  ~VideoWakeLockPictureInPictureService() override = default;

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(mojo::PendingReceiver<mojom::blink::PictureInPictureService>(
        std::move(handle)));
  }

  void StartSession(
      uint32_t,
      mojo::PendingAssociatedRemote<media::mojom::blink::MediaPlayer>,
      const viz::SurfaceId&,
      const gfx::Size&,
      bool,
      mojo::PendingRemote<mojom::blink::PictureInPictureSessionObserver>,
      const gfx::Rect&,
      bool,
      const media::VideoSpatialFormat&,
      StartSessionCallback callback) override {
    mojo::PendingRemote<mojom::blink::PictureInPictureSession> session_remote;
    session_ = std::make_unique<VideoWakeLockPictureInPictureSession>(
        session_remote.InitWithNewPipeAndPassReceiver());

    std::move(callback).Run(std::move(session_remote), gfx::Size());
  }

 private:
  mojo::Receiver<mojom::blink::PictureInPictureService> receiver_;
  std::unique_ptr<VideoWakeLockPictureInPictureSession> session_;
};

class VideoWakeLockMediaPlayer final : public EmptyWebMediaPlayer {
 public:
  ReadyState GetReadyState() const override { return kReadyStateHaveMetadata; }
  void OnRequestPictureInPicture() override {
    // Use a fake but valid viz::SurfaceId.
    surface_id_ = viz::SurfaceId(
        viz::FrameSinkId(1, 1),
        viz::LocalSurfaceId(
            11, base::UnguessableToken::CreateForTesting(0x111111, 0)));
  }
  std::optional<viz::SurfaceId> GetSurfaceId() override { return surface_id_; }

  bool HasAudio() const override { return has_audio_; }
  void SetHasAudio(bool has_audio) { has_audio_ = has_audio; }
  bool HasVideo() const override { return has_video_; }
  void SetHasVideo(bool has_video) { has_video_ = has_video; }

  gfx::Size NaturalSize() const override { return size_; }
  gfx::Size VisibleSize() const override { return size_; }
  void SetSize(const gfx::Size& size) { size_ = size; }

 private:
  bool has_audio_ = true;
  bool has_video_ = true;
  gfx::Size size_ = kNormalVideoSize;
  std::optional<viz::SurfaceId> surface_id_;
};

class VideoWakeLockFrameClient : public test::MediaStubLocalFrameClient {
 public:
  explicit VideoWakeLockFrameClient(std::unique_ptr<WebMediaPlayer> player)
      : test::MediaStubLocalFrameClient(std::move(player)) {}
  VideoWakeLockFrameClient(const VideoWakeLockFrameClient&) = delete;
  VideoWakeLockFrameClient& operator=(const VideoWakeLockFrameClient&) = delete;
};

class VideoWakeLockTestWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  explicit VideoWakeLockTestWebFrameClient(
      std::unique_ptr<WebMediaPlayer> web_media_player)
      : web_media_player_(std::move(web_media_player)) {}

  std::unique_ptr<WebMediaPlayer> CreateMediaPlayer(
      const WebMediaPlayerSource&,
      WebMediaPlayerClient* client,
      blink::MediaInspectorContext*,
      WebMediaPlayerEncryptedMediaClient*,
      WebContentDecryptionModule*,
      const WebString& sink_id,
      const cc::LayerTreeSettings* settings,
      scoped_refptr<base::TaskRunner> compositor_worker_task_runner) override {
    media_player_client_ = static_cast<MediaPlayerClient*>(client);
    return std::move(web_media_player_);
  }

  MediaPlayerClient* media_player_client() const {
    return media_player_client_;
  }

  void SetWebMediaPlayer(std::unique_ptr<WebMediaPlayer> web_media_player) {
    web_media_player_ = std::move(web_media_player);
  }

 private:
  Persistent<MediaPlayerClient> media_player_client_ = nullptr;
  std::unique_ptr<WebMediaPlayer> web_media_player_;
};

class VideoWakeLockTest : public testing::Test {
 public:
  void SetUp() override {
    auto media_player = std::make_unique<VideoWakeLockMediaPlayer>();
    media_player_ = media_player.get();
    client_ = std::make_unique<VideoWakeLockTestWebFrameClient>(
        std::move(media_player));

    helper_.Initialize(client_.get());
    helper_.Resize(kWindowSize);

    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::PictureInPictureService::Name_,
        BindRepeating(&VideoWakeLockPictureInPictureService::Bind,
                      Unretained(&pip_service_)));

    fake_layer_ = cc::Layer::Create();

    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
        "<body><div></div><video></video></body>");
    video_ = To<HTMLVideoElement>(
        GetDocument().QuerySelector(AtomicString("video")));
    div_ = To<HTMLDivElement>(GetDocument().QuerySelector(AtomicString("div")));
    SetFakeCcLayer(fake_layer_.get());
    video_->SetReadyState(HTMLMediaElement::ReadyState::kHaveMetadata);
    video_wake_lock_ = MakeGarbageCollected<VideoWakeLock>(*video_.Get());
    video_->SetSrc(AtomicString("http://example.com/foo.mp4"));
    test::RunPendingTasks();

    GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                                 true);
  }

  void TearDown() override {
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::PictureInPictureService::Name_, {});
  }

  HTMLVideoElement* Video() const { return video_.Get(); }
  VideoWakeLock* GetVideoWakeLock() const { return video_wake_lock_.Get(); }
  VideoWakeLockMediaPlayer* GetMediaPlayer() const { return media_player_; }
  MediaPlayerClient* GetMediaPlayerClient() const {
    return client_->media_player_client();
  }

  LocalFrame& GetFrame() const { return *helper_.LocalMainFrame()->GetFrame(); }
  Page& GetPage() const { return *GetDocument().GetPage(); }

  void UpdateAllLifecyclePhasesForTest() {
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  }

  Document& GetDocument() const { return *GetFrame().GetDocument(); }

  void SetFakeCcLayer(cc::Layer* layer) { video_->SetCcLayer(layer); }

  void SimulatePlaying() {
    video_wake_lock_->Invoke(GetFrame().DomWindow(),
                             Event::Create(event_type_names::kPlaying));
  }

  void SimulatePause() {
    video_wake_lock_->Invoke(GetFrame().DomWindow(),
                             Event::Create(event_type_names::kPause));
  }

  void SimulateEnterPictureInPicture() {
    PictureInPictureController::From(GetDocument())
        .EnterPictureInPicture(Video(), /*promise=*/nullptr);

    MakeGarbageCollected<WaitForEvent>(
        video_.Get(), event_type_names::kEnterpictureinpicture);
  }

  void SimulateLeavePictureInPicture() {
    PictureInPictureController::From(GetDocument())
        .ExitPictureInPicture(Video(), nullptr);

    MakeGarbageCollected<WaitForEvent>(
        video_.Get(), event_type_names::kLeavepictureinpicture);
  }

  void SimulateContextPause() {
    GetFrame().DomWindow()->SetLifecycleState(
        mojom::FrameLifecycleState::kPaused);
  }

  void SimulateContextRunning() {
    GetFrame().DomWindow()->SetLifecycleState(
        mojom::FrameLifecycleState::kRunning);
  }

  void SimulateContextDestroyed() { GetFrame().DomWindow()->FrameDestroyed(); }

  void SimulateNetworkState(HTMLMediaElement::NetworkState network_state) {
    video_->SetNetworkState(network_state);
  }

  void ProcessEvents() { test::RunPendingTasks(); }

  void UpdateObservers() {
    UpdateAllLifecyclePhasesForTest();
    task_environment_.FastForwardBy(VideoWakeLock::kIntersectionObserverDelay +
                                    base::Microseconds(1));
    test::RunPendingTasks();
  }

  void HideVideo() {
    video_->SetInlineStyleProperty(CSSPropertyID::kDisplay, CSSValueID::kNone);
  }

  void ShowVideo() {
    video_->SetInlineStyleProperty(CSSPropertyID::kDisplay, CSSValueID::kBlock);
  }

  bool HasWakeLock() { return GetVideoWakeLock()->active_for_tests(); }

  void SetDivHeight(double height_in_pixels) {
    div_->SetInlineStyleProperty(CSSPropertyID::kHeight, height_in_pixels,
                                 CSSPrimitiveValue::UnitType::kPixels);
    div_->SetInlineStyleProperty(CSSPropertyID::kWidth, kWindowSize.width(),
                                 CSSPrimitiveValue::UnitType::kPixels);
  }

  HTMLDivElement* div() { return div_; }
  HTMLVideoElement* video() { return video_; }

  void RecreateWebMediaPlayer() {
    auto media_player = std::make_unique<VideoWakeLockMediaPlayer>();
    media_player_ = media_player.get();
    client_->SetWebMediaPlayer(std::move(media_player));
  }

 private:
  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<VideoWakeLockTestWebFrameClient> client_;
  Persistent<HTMLDivElement> div_;
  Persistent<HTMLVideoElement> video_;
  Persistent<VideoWakeLock> video_wake_lock_;

  raw_ptr<VideoWakeLockMediaPlayer, UnprotectedInRelease | DanglingUntriaged>
      media_player_ = nullptr;
  scoped_refptr<cc::Layer> fake_layer_;

  VideoWakeLockPictureInPictureService pip_service_;
  frame_test_helpers::WebViewHelper helper_;
};

TEST_F(VideoWakeLockTest, NoLockByDefault) {
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, PlayingVideoRequestsLock) {
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, PausingVideoCancelsLock) {
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  SimulatePause();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, HiddingPageCancelsLock) {
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, PlayingWhileHiddenDoesNotRequestLock) {
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  SimulatePlaying();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, ShowingPageRequestsLock) {
  SimulatePlaying();
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  EXPECT_FALSE(HasWakeLock());

  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               false);
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, ShowingPageDoNotRequestsLockIfPaused) {
  SimulatePlaying();
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  EXPECT_FALSE(HasWakeLock());

  SimulatePause();
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               false);
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, RemotePlaybackDisconnectedDoesNotCancelLock) {
  SimulatePlaying();
  GetVideoWakeLock()->OnRemotePlaybackStateChanged(
      mojom::blink::PresentationConnectionState::CLOSED);
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, RemotePlaybackConnectingDoesNotCancelLock) {
  SimulatePlaying();
  GetVideoWakeLock()->OnRemotePlaybackStateChanged(
      mojom::blink::PresentationConnectionState::CONNECTING);
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, ActiveRemotePlaybackCancelsLock) {
  SimulatePlaying();
  GetVideoWakeLock()->OnRemotePlaybackStateChanged(
      mojom::blink::PresentationConnectionState::CLOSED);
  EXPECT_TRUE(HasWakeLock());

  GetVideoWakeLock()->OnRemotePlaybackStateChanged(
      mojom::blink::PresentationConnectionState::CONNECTED);
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, LeavingRemotePlaybackResumesLock) {
  SimulatePlaying();
  GetVideoWakeLock()->OnRemotePlaybackStateChanged(
      mojom::blink::PresentationConnectionState::CONNECTED);
  EXPECT_FALSE(HasWakeLock());

  GetVideoWakeLock()->OnRemotePlaybackStateChanged(
      mojom::blink::PresentationConnectionState::CLOSED);
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, PictureInPictureLocksWhenPageNotVisible) {
  SimulatePlaying();
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  EXPECT_FALSE(HasWakeLock());

  SimulateEnterPictureInPicture();
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, PictureInPictureDoesNoLockWhenPaused) {
  SimulatePlaying();
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  EXPECT_FALSE(HasWakeLock());

  SimulatePause();
  SimulateEnterPictureInPicture();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, LeavingPictureInPictureCancelsLock) {
  SimulatePlaying();
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  SimulateEnterPictureInPicture();
  EXPECT_TRUE(HasWakeLock());

  SimulateLeavePictureInPicture();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, RemotingVideoInPictureInPictureDoesNotRequestLock) {
  SimulatePlaying();
  SimulateEnterPictureInPicture();
  GetVideoWakeLock()->OnRemotePlaybackStateChanged(
      mojom::blink::PresentationConnectionState::CONNECTED);
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, PausingContextCancelsLock) {
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  SimulateContextPause();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, ResumingContextResumesLock) {
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  SimulateContextPause();
  EXPECT_FALSE(HasWakeLock());

  SimulateContextRunning();
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, DestroyingContextCancelsLock) {
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  SimulateContextDestroyed();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, LoadingCancelsLock) {
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  // The network state has to be non-empty for the resetting to actually kick.
  SimulateNetworkState(HTMLMediaElement::kNetworkIdle);

  Video()->SetSrc(g_empty_atom);
  test::RunPendingTasks();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, MutedHiddenVideoDoesNotTakeLock) {
  Video()->setMuted(true);
  HideVideo();
  UpdateObservers();

  SimulatePlaying();

  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, AudibleHiddenVideoTakesLock) {
  Video()->setMuted(false);
  HideVideo();
  UpdateObservers();

  SimulatePlaying();

  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, UnmutingHiddenVideoTakesLock) {
  Video()->setMuted(true);
  HideVideo();
  UpdateObservers();

  SimulatePlaying();
  EXPECT_FALSE(HasWakeLock());

  Video()->setMuted(false);
  test::RunPendingTasks();
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, MutingHiddenVideoReleasesLock) {
  Video()->setMuted(false);
  HideVideo();
  UpdateObservers();

  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  Video()->setMuted(true);
  test::RunPendingTasks();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, HidingAudibleVideoDoesNotReleaseLock) {
  Video()->setMuted(false);
  ShowVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  HideVideo();
  UpdateObservers();
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, HidingMutedVideoReleasesLock) {
  Video()->setMuted(true);
  ShowVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  HideVideo();
  UpdateObservers();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, HiddenMutedVideoAlwaysVisibleInPictureInPicture) {
  Video()->setMuted(true);
  HideVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_FALSE(HasWakeLock());

  SimulateEnterPictureInPicture();
  EXPECT_TRUE(HasWakeLock());

  SimulateLeavePictureInPicture();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, VideoWithNoFramesReleasesLock) {
  GetMediaPlayer()->SetHasVideo(false);
  SimulatePlaying();

  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, VideoWithFramesTakesLock) {
  GetMediaPlayer()->SetHasVideo(true);
  SimulatePlaying();

  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, HidingVideoOnlyReleasesLock) {
  GetMediaPlayer()->SetHasAudio(false);
  ShowVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  HideVideo();
  UpdateObservers();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, SmallMutedVideoDoesNotTakeLock) {
  ASSERT_LT(
      kSmallVideoSize.Area64() / static_cast<double>(kWindowSize.Area64()),
      GetVideoWakeLock()->GetSizeThresholdForTests());
  ASSERT_GT(
      kNormalVideoSize.Area64() / static_cast<double>(kWindowSize.Area64()),
      GetVideoWakeLock()->GetSizeThresholdForTests());

  // Set player to take less than 20% of the page and mute it.
  GetMediaPlayer()->SetSize(kSmallVideoSize);
  Video()->setMuted(true);

  ShowVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_FALSE(HasWakeLock());

  // Unmuting the video should take the lock.
  Video()->setMuted(false);
  ProcessEvents();
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, SizeChangeTakesLock) {
  // Set player to take less than 20% of the page and mute it.
  GetMediaPlayer()->SetSize(kSmallVideoSize);
  Video()->setMuted(true);

  ShowVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_FALSE(HasWakeLock());

  // Resizing the video should take the lock.
  GetMediaPlayer()->SetSize(kNormalVideoSize);
  GetMediaPlayerClient()->SizeChanged();
  UpdateObservers();
  EXPECT_TRUE(HasWakeLock());

  // Getting too small should release the lock.
  GetMediaPlayer()->SetSize(kSmallVideoSize);
  GetMediaPlayerClient()->SizeChanged();
  UpdateObservers();
  EXPECT_FALSE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, MutedVideoTooFarOffscreenDoesNotTakeLock) {
  Video()->setMuted(true);

  // Move enough of the video off screen to not take the lock.
  const auto kThreshold = GetVideoWakeLock()->visibility_threshold_for_tests();
  SetDivHeight(kWindowSize.height() - kNormalVideoSize.height() +
               (1 - kThreshold) * kNormalVideoSize.height());

  ShowVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_FALSE(HasWakeLock());

  // Scroll video far enough back on screen.
  SetDivHeight(kWindowSize.height() - kNormalVideoSize.height() +
               (1 - kThreshold * 1.10) * kNormalVideoSize.height());
  UpdateObservers();
  EXPECT_TRUE(HasWakeLock());
}

TEST_F(VideoWakeLockTest, WakeLockTracksDocumentsPage) {
  // Create a document that has no Page.
  auto* another_document = Document::Create(GetDocument());
  ASSERT_FALSE(another_document->GetPage());

  // Move the video there, and notify our wake lock.
  another_document->AppendChild(video());
  GetVideoWakeLock()->ElementDidMoveToNewDocument();
  EXPECT_FALSE(GetVideoWakeLock()->GetPage());

  // Move the video back to the main page and verify that the wake lock notices.
  div()->AppendChild(video());
  GetVideoWakeLock()->ElementDidMoveToNewDocument();
  EXPECT_EQ(GetVideoWakeLock()->GetPage(), video()->GetDocument().GetPage());
}

TEST_F(VideoWakeLockTest, VideoOnlyMediaStreamAlwaysTakesLock) {
  // Default player is consumed on the first src=file load, so we must provide a
  // new one for the MediaStream load below.
  RecreateWebMediaPlayer();

  // The "with audio" case is the same as the src=file case, so we only test the
  // video only MediaStream case here.
  GetMediaPlayer()->SetHasAudio(false);

  MediaStreamComponentVector dummy_components;
  auto* descriptor = MakeGarbageCollected<MediaStreamDescriptor>(
      dummy_components, dummy_components);
  Video()->SetSrcObjectVariant(descriptor);
  test::RunPendingTasks();

  ASSERT_EQ(Video()->GetLoadType(), WebMediaPlayer::kLoadTypeMediaStream);
  EXPECT_FALSE(HasWakeLock());

  GetMediaPlayer()->SetSize(kNormalVideoSize);
  ShowVideo();
  UpdateObservers();
  SimulatePlaying();
  EXPECT_TRUE(HasWakeLock());

  // Set player to take less than 20% of the page and ensure wake lock is held.
  GetMediaPlayer()->SetSize(kSmallVideoSize);
  GetMediaPlayerClient()->SizeChanged();
  UpdateObservers();
  EXPECT_TRUE(HasWakeLock());

  // Move the video offscreen and ensure the wake lock is still held.
  SetDivHeight(kWindowSize.height());
  UpdateObservers();
  EXPECT_TRUE(HasWakeLock());

  // Hiding the page should release the lock, and showing it again should
  // re-acquire the lock even while the MediaStream is small and offscreen.
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  EXPECT_FALSE(HasWakeLock());
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               false);
  EXPECT_TRUE(HasWakeLock());

  // Ensure normal wake lock release.
  SimulatePause();
  EXPECT_FALSE(HasWakeLock());
}

namespace {

class FakeWakeLock final : public device::mojom::blink::WakeLock {
 public:
  FakeWakeLock() = default;
  ~FakeWakeLock() override = default;

  void Bind(mojo::PendingReceiver<device::mojom::blink::WakeLock> receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
    receiver_.set_disconnect_handler(
        BindOnce(&FakeWakeLock::OnDisconnect, Unretained(this)));
  }

  void RequestWakeLock() override { is_active_ = true; }
  void CancelWakeLock() override { is_active_ = false; }
  void AddClient(
      mojo::PendingReceiver<device::mojom::blink::WakeLock>) override {}
  void ChangeType(device::mojom::WakeLockType, ChangeTypeCallback cb) override {
    std::move(cb).Run(true);
  }
  void HasWakeLockForTests(HasWakeLockForTestsCallback cb) override {
    std::move(cb).Run(is_active_);
  }

  bool is_active() const { return is_active_; }
  bool is_bound() const { return receiver_.is_bound(); }

 private:
  void OnDisconnect() {
    receiver_.reset();
    is_active_ = false;
  }

  mojo::Receiver<device::mojom::blink::WakeLock> receiver_{this};
  bool is_active_ = false;
};

class FakeWakeLockService final : public blink::mojom::blink::WakeLockService {
 public:
  FakeWakeLockService() = default;
  ~FakeWakeLockService() override = default;

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<blink::mojom::blink::WakeLockService>(
                       std::move(handle)));
  }

  void GetWakeLock(device::mojom::WakeLockType,
                   device::mojom::WakeLockReason,
                   const String&,
                   mojo::PendingReceiver<device::mojom::blink::WakeLock>
                       wake_lock) override {
    ++get_wake_lock_count_;
    wake_lock_.Bind(std::move(wake_lock));
  }

  const FakeWakeLock& wake_lock() const { return wake_lock_; }
  int get_wake_lock_count() const { return get_wake_lock_count_; }

 private:
  mojo::ReceiverSet<blink::mojom::blink::WakeLockService> receivers_;
  FakeWakeLock wake_lock_;
  int get_wake_lock_count_ = 0;
};

// Helper that binds a FakeWakeLockService to `frame`'s BrowserInterfaceBroker
// and clears the testing binder on destruction.
class ScopedFakeWakeLockService {
 public:
  explicit ScopedFakeWakeLockService(LocalFrame& frame) : frame_(&frame) {
    frame_->GetBrowserInterfaceBroker().SetBinderForTesting(
        blink::mojom::blink::WakeLockService::Name_,
        BindRepeating(&FakeWakeLockService::Bind, Unretained(&service_)));
  }

  ~ScopedFakeWakeLockService() {
    frame_->GetBrowserInterfaceBroker().SetBinderForTesting(
        blink::mojom::blink::WakeLockService::Name_, {});
  }

  const FakeWakeLock& wake_lock() const { return service_.wake_lock(); }
  int get_wake_lock_count() const { return service_.get_wake_lock_count(); }

 private:
  Persistent<LocalFrame> frame_;
  FakeWakeLockService service_;
};

// Helper that creates a second WebView/LocalFrame with its own bound
// BrowserInterfaceBroker (distinct from GetEmptyBrowserInterfaceBroker()) and
// a FakeWakeLockService, optionally configured as a same-origin Document PiP
// window for `opener_frame`.
class ScopedTestWindow {
 public:
  ScopedTestWindow(LocalFrame* opener_frame,
                   mojom::blink::PageVisibilityState initial_visibility,
                   std::unique_ptr<frame_test_helpers::TestWebFrameClient>
                       frame_client = nullptr)
      : opener_frame_(opener_frame),
        frame_client_(
            frame_client
                ? std::move(frame_client)
                : std::make_unique<frame_test_helpers::TestWebFrameClient>()) {
    web_view_ = helper_.CreateWebView(&web_view_client_,
                                      /*compositing_enabled=*/true);
    web_view_->GetPage()->UpdateColorProvidersForTest();

    mojo::PendingRemote<mojom::blink::BrowserInterfaceBroker> broker_remote;
    broker_receiver_ = broker_remote.InitWithNewPipeAndPassReceiver();
    WebLocalFrame* web_frame = WebLocalFrame::CreateMainFrame(
        web_view_, frame_client_.get(), nullptr, std::move(broker_remote),
        LocalFrameToken(), DocumentToken(), base::UnguessableToken::Create(),
        InitiatorStateToken(), /*policy_container=*/nullptr,
        /*opener=*/nullptr, WebString(),
        network::mojom::WebSandboxFlags::kNone);
    frame_client_->Bind(web_frame, nullptr);
    frame_test_helpers::TestWebFrameWidget* widget =
        helper_.CreateFrameWidgetAndInitializeCompositing(web_frame);
    web_view_->DidAttachLocalMainFrame();
    widget->SetWindowRectSynchronouslyForTesting(gfx::Rect(kWindowSize));

    LocalFrame* local_frame = frame();
    if (opener_frame_) {
      opener_frame_->GetDocument()
          ->domWindow()
          ->GetSecurityContext()
          .SetSecurityOriginForTesting(
              SecurityOrigin::CreateFromString("https://example.com"));
      local_frame->GetDocument()
          ->domWindow()
          ->GetSecurityContext()
          .SetSecurityOriginForTesting(
              SecurityOrigin::CreateFromString("https://example.com"));
      local_frame->GetDocument()
          ->domWindow()
          ->set_is_picture_in_picture_window_for_testing(true);
      test::SetDocumentPictureInPictureOwnerForTesting(
          *local_frame->GetDocument(), opener_frame_->DomWindow());
    }
    local_frame->GetDocument()->GetPage()->SetVisibilityState(
        initial_visibility, true);
    wake_lock_service_.emplace(*local_frame);
  }

  ~ScopedTestWindow() {
    wake_lock_service_.reset();
    if (opener_frame_) {
      frame()->SetOpener(nullptr);
    }
    web_view_.ExtractAsDangling()->Close();
  }

  LocalFrame* frame() const {
    return To<WebLocalFrameImpl>(web_view_->MainFrame())->GetFrame();
  }
  Document& document() const { return *frame()->GetDocument(); }
  Page& page() const { return *document().GetPage(); }
  const ScopedFakeWakeLockService& wake_lock_service() const {
    return *wake_lock_service_;
  }

 private:
  ScopedDocumentPictureInPictureAPIForTest scoped_pip_feature_{true};
  Persistent<LocalFrame> opener_frame_;
  WebViewClient web_view_client_;
  std::unique_ptr<frame_test_helpers::TestWebFrameClient> frame_client_;
  frame_test_helpers::WebViewHelper helper_;
  mojo::PendingReceiver<mojom::blink::BrowserInterfaceBroker> broker_receiver_;
  raw_ptr<WebViewImpl> web_view_ = nullptr;
  std::optional<ScopedFakeWakeLockService> wake_lock_service_;
};

}  // namespace

TEST_F(VideoWakeLockTest, ElementDidMoveToNewDocumentRebindsWakeLockService) {
  ScopedFakeWakeLockService opener_service(GetFrame());
  ScopedTestWindow pip_window(&GetFrame(),
                              mojom::blink::PageVisibilityState::kVisible);
  ASSERT_NE(&GetFrame().GetBrowserInterfaceBroker(),
            &pip_window.frame()->GetBrowserInterfaceBroker());

  // Start playing in the opener document; wake lock binds to opener.
  SimulatePlaying();
  ProcessEvents();
  EXPECT_TRUE(HasWakeLock());
  EXPECT_EQ(opener_service.get_wake_lock_count(), 1);
  EXPECT_TRUE(opener_service.wake_lock().is_bound());
  EXPECT_TRUE(opener_service.wake_lock().is_active());
  EXPECT_EQ(pip_window.wake_lock_service().get_wake_lock_count(), 0);
  EXPECT_FALSE(pip_window.wake_lock_service().wake_lock().is_active());

  // Move the video into the Document PiP window and hide the opener page.
  pip_window.document().body()->AppendChild(video());
  GetVideoWakeLock()->ElementDidMoveToNewDocument();
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               false);
  ProcessEvents();

  EXPECT_TRUE(HasWakeLock());
  EXPECT_FALSE(opener_service.wake_lock().is_bound());
  EXPECT_FALSE(opener_service.wake_lock().is_active());
  EXPECT_EQ(pip_window.wake_lock_service().get_wake_lock_count(), 1);
  EXPECT_TRUE(pip_window.wake_lock_service().wake_lock().is_bound());
  EXPECT_TRUE(pip_window.wake_lock_service().wake_lock().is_active());
}

TEST_F(VideoWakeLockTest, ElementDidMoveToHiddenDocumentCancelsOldWakeLock) {
  ScopedFakeWakeLockService opener_service(GetFrame());
  ScopedTestWindow pip_window(&GetFrame(),
                              mojom::blink::PageVisibilityState::kHidden);

  SimulatePlaying();
  ProcessEvents();
  EXPECT_TRUE(HasWakeLock());
  EXPECT_TRUE(opener_service.wake_lock().is_active());

  // Moving to a hidden document should cancel and disconnect the old wake lock
  // without binding to the hidden document yet.
  pip_window.document().body()->AppendChild(video());
  GetVideoWakeLock()->ElementDidMoveToNewDocument();
  ProcessEvents();

  EXPECT_FALSE(HasWakeLock());
  EXPECT_FALSE(opener_service.wake_lock().is_bound());
  EXPECT_FALSE(opener_service.wake_lock().is_active());
  EXPECT_EQ(pip_window.wake_lock_service().get_wake_lock_count(), 0);

  // Showing the new document should bind and acquire the wake lock on it.
  pip_window.page().SetVisibilityState(
      mojom::blink::PageVisibilityState::kVisible, false);
  ProcessEvents();

  EXPECT_TRUE(HasWakeLock());
  EXPECT_EQ(pip_window.wake_lock_service().get_wake_lock_count(), 1);
  EXPECT_TRUE(pip_window.wake_lock_service().wake_lock().is_active());
}

TEST_F(VideoWakeLockTest, ElementDidMoveToNewDocumentRebindsAfterPause) {
  ScopedFakeWakeLockService opener_service(GetFrame());
  ScopedTestWindow pip_window(&GetFrame(),
                              mojom::blink::PageVisibilityState::kVisible);

  // Acquire and release a wake lock in the opener; the remote remains bound
  // until the element moves.
  SimulatePlaying();
  ProcessEvents();
  EXPECT_TRUE(opener_service.wake_lock().is_active());
  SimulatePause();
  ProcessEvents();
  EXPECT_FALSE(HasWakeLock());
  EXPECT_TRUE(opener_service.wake_lock().is_bound());
  EXPECT_FALSE(opener_service.wake_lock().is_active());

  // Move while paused: old remote should reset without binding the new one.
  pip_window.document().body()->AppendChild(video());
  GetVideoWakeLock()->ElementDidMoveToNewDocument();
  ProcessEvents();
  EXPECT_FALSE(HasWakeLock());
  EXPECT_FALSE(opener_service.wake_lock().is_bound());
  EXPECT_EQ(pip_window.wake_lock_service().get_wake_lock_count(), 0);

  // Playing in the new document should bind to the new document's service.
  SimulatePlaying();
  ProcessEvents();
  EXPECT_TRUE(HasWakeLock());
  EXPECT_EQ(opener_service.get_wake_lock_count(), 1);
  EXPECT_FALSE(opener_service.wake_lock().is_active());
  EXPECT_EQ(pip_window.wake_lock_service().get_wake_lock_count(), 1);
  EXPECT_TRUE(pip_window.wake_lock_service().wake_lock().is_active());
}

TEST_F(VideoWakeLockTest,
       ElementDidMoveToNewDocumentDetachesOldExecutionContext) {
  ScopedFakeWakeLockService first_service(GetFrame());
  ScopedTestWindow second_window(
      /*opener_frame=*/nullptr, mojom::blink::PageVisibilityState::kVisible,
      std::make_unique<VideoWakeLockTestWebFrameClient>(
          std::make_unique<VideoWakeLockMediaPlayer>()));

  SimulatePlaying();
  ProcessEvents();
  EXPECT_TRUE(first_service.wake_lock().is_active());

  // Move to a separate document, load the media player in the new frame, and
  // start playing there.
  second_window.document().body()->AppendChild(video());
  GetVideoWakeLock()->ElementDidMoveToNewDocument();
  video()->SetSrc(AtomicString("http://example.com/bar.mp4"));
  ProcessEvents();
  SimulatePlaying();
  ProcessEvents();

  EXPECT_TRUE(HasWakeLock());
  EXPECT_FALSE(first_service.wake_lock().is_bound());
  EXPECT_EQ(second_window.wake_lock_service().get_wake_lock_count(), 1);
  EXPECT_TRUE(second_window.wake_lock_service().wake_lock().is_bound());
  EXPECT_TRUE(second_window.wake_lock_service().wake_lock().is_active());

  // Destroying the old document's ExecutionContext must not reset the new
  // document's wake lock remote.
  SimulateContextDestroyed();
  ProcessEvents();

  EXPECT_TRUE(HasWakeLock());
  EXPECT_TRUE(second_window.wake_lock_service().wake_lock().is_bound());
  EXPECT_TRUE(second_window.wake_lock_service().wake_lock().is_active());
}

TEST_F(VideoWakeLockTest, ElementDidMoveToNonPipDocumentDoesNotLeakWakeLock) {
  ScopedFakeWakeLockService first_service(GetFrame());
  ScopedTestWindow second_window(
      /*opener_frame=*/nullptr, mojom::blink::PageVisibilityState::kVisible,
      std::make_unique<VideoWakeLockTestWebFrameClient>(
          std::make_unique<VideoWakeLockMediaPlayer>()));

  // Use a dedicated <video> element without the fixture's extra standalone
  // VideoWakeLock so this directly exercises HTMLVideoElement's own wake_lock_.
  RecreateWebMediaPlayer();
  auto* test_video = To<HTMLVideoElement>(
      GetDocument().CreateRawElement(html_names::kVideoTag));
  GetDocument().body()->AppendChild(test_video);
  test_video->SetSrc(AtomicString("http://example.com/foo.mp4"));
  ProcessEvents();

  test_video->DispatchEvent(*Event::Create(event_type_names::kPlaying));
  ProcessEvents();
  EXPECT_EQ(first_service.get_wake_lock_count(), 1);
  EXPECT_TRUE(first_service.wake_lock().is_active());

  // Move to a visible non-PiP document (triggering HTMLVideoElement::
  // DidMoveToNewDocument, which tears down the media player and queues an
  // async reload in `second_window`) and immediately destroy the old document
  // before any async `emptied` event can run.
  second_window.document().body()->AppendChild(test_video);
  SimulateContextDestroyed();
  ProcessEvents();

  EXPECT_FALSE(first_service.wake_lock().is_bound());
  EXPECT_FALSE(first_service.wake_lock().is_active());
  EXPECT_EQ(second_window.wake_lock_service().get_wake_lock_count(), 0);
  EXPECT_FALSE(second_window.wake_lock_service().wake_lock().is_active());

  // Even after the reloaded (paused) player is ready in `second_window`,
  // visibility updates must not acquire a wake lock from stale `playing_`
  // state.
  ASSERT_TRUE(test_video->HasVideo());
  second_window.page().SetVisibilityState(
      mojom::blink::PageVisibilityState::kHidden, false);
  second_window.page().SetVisibilityState(
      mojom::blink::PageVisibilityState::kVisible, false);
  ProcessEvents();

  EXPECT_EQ(second_window.wake_lock_service().get_wake_lock_count(), 0);
  EXPECT_FALSE(second_window.wake_lock_service().wake_lock().is_active());
}

}  // namespace blink
