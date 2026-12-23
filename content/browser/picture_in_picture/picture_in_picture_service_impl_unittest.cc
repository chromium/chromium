// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/picture_in_picture/picture_in_picture_service_impl.h"

#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "content/browser/bad_message.h"
#include "content/browser/media/session/media_session_impl.h"
#include "content/browser/picture_in_picture/picture_in_picture_session.h"
#include "content/browser/picture_in_picture/video_picture_in_picture_window_controller_impl.h"
#include "content/public/browser/overlay_window.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "media/base/picture_in_picture_events_info.h"
#include "media/base/video_spatial_format.h"
#include "media/mojo/mojom/media_player.mojom.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/picture_in_picture/picture_in_picture.mojom.h"
#include "ui/gfx/geometry/size.h"

using testing::_;

namespace content {

class DummyPictureInPictureSessionObserver final
    : public blink::mojom::PictureInPictureSessionObserver {
 public:
  DummyPictureInPictureSessionObserver() = default;

  DummyPictureInPictureSessionObserver(
      const DummyPictureInPictureSessionObserver&) = delete;
  DummyPictureInPictureSessionObserver& operator=(
      const DummyPictureInPictureSessionObserver&) = delete;

  ~DummyPictureInPictureSessionObserver() override = default;

  // Implementation of PictureInPictureSessionObserver.
  void OnWindowSizeChanged(const gfx::Size&) override {}
  void OnStopped() override {}
};

class PictureInPictureDelegate : public WebContentsDelegate {
 public:
  PictureInPictureDelegate() = default;

  PictureInPictureDelegate(const PictureInPictureDelegate&) = delete;
  PictureInPictureDelegate& operator=(const PictureInPictureDelegate&) = delete;

  MOCK_METHOD(PictureInPictureResult,
              EnterPictureInPicture,
              (WebContents*),
              (override));
  MOCK_METHOD(void, ExitPictureInPicture, (), (override));
  MOCK_METHOD(bool, IsPictureInPictureEnabled, (), (const, override));
  MOCK_METHOD(bool, IsImmersivePlaybackEnabled, (), (const, override));
  MOCK_METHOD(void,
              RequestImmersivePlaybackConfirmation,
              (const ImmersiveOptions&,
               base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>),
              (override));

  void EnterFullscreenModeForTab(
      RenderFrameHost* requesting_frame,
      const blink::mojom::FullscreenOptions& options) override {
    is_fullscreen_ = true;
  }

  void ExitFullscreenModeForTab(WebContents* web_contents) override {
    is_fullscreen_ = false;
  }

  bool IsFullscreenForTabOrPending(const WebContents* web_contents) override {
    return is_fullscreen_;
  }

 private:
  bool is_fullscreen_ = false;
};

class TestOverlayWindow : public VideoOverlayWindow {
 public:
  TestOverlayWindow() = default;

  TestOverlayWindow(const TestOverlayWindow&) = delete;
  TestOverlayWindow& operator=(const TestOverlayWindow&) = delete;

  ~TestOverlayWindow() override {}

  static std::unique_ptr<VideoOverlayWindow> Create(
      VideoPictureInPictureWindowController* controller) {
    return std::unique_ptr<VideoOverlayWindow>(
        new testing::NiceMock<TestOverlayWindow>());
  }

  bool IsActive() const override { return false; }
  void Close() override {}
  void ShowInactive() override {
    if (on_show_inactive_) {
      std::move(on_show_inactive_).Run();
    }
  }
  void set_on_show_inactive(base::OnceClosure callback) {
    on_show_inactive_ = std::move(callback);
  }
  void Hide() override {}
  bool IsVisible() const override { return false; }
  gfx::Rect GetBounds() override { return gfx::Rect(size_); }
  void UpdateNaturalSize(const gfx::Size& natural_size) override {
    size_ = natural_size;
  }
  void SetPlaybackState(PlaybackState playback_state) override {}
  void SetPlayPauseButtonVisibility(bool is_visible) override {}
  void SetSkipAdButtonVisibility(bool is_visible) override {}
  void SetNextTrackButtonVisibility(bool is_visible) override {}
  void SetPreviousTrackButtonVisibility(bool is_visible) override {}
  void SetHidePictureInPictureButtonVisibility(bool is_visible) override {}
  void SetMicrophoneMuted(bool muted) override {}
  void SetCameraState(bool turned_on) override {}
  void SetMediaMuted(bool muted) override {}
  void SetToggleMicrophoneButtonVisibility(bool is_visible) override {}
  void SetToggleCameraButtonVisibility(bool is_visible) override {}
  void SetHangUpButtonVisibility(bool is_visible) override {}
  void SetNextSlideButtonVisibility(bool is_visible) override {}
  void SetPreviousSlideButtonVisibility(bool is_visible) override {}
  void SetMediaPosition(const media_session::MediaPosition&) override {}
  void SetSourceTitle(const std::u16string& source_title) override {}
  void SetFaviconImages(
      const std::vector<media_session::MediaImage>& images) override {}
  void SetSurfaceId(const viz::SurfaceId& surface_id) override {
    surface_id_ = surface_id;
  }
  const viz::SurfaceId& surface_id() const { return surface_id_; }
  void SetPlaybackControlsVisibility(bool is_visible) override {}
  MOCK_METHOD(void,
              SetImmersiveVideoOptions,
              (const ImmersiveOptions& options),
              (override));

 private:
  gfx::Size size_;
  viz::SurfaceId surface_id_;
  base::OnceClosure on_show_inactive_;
};

class PictureInPictureTestBrowserClient : public TestContentBrowserClient {
 public:
  PictureInPictureTestBrowserClient() = default;
  ~PictureInPictureTestBrowserClient() override = default;

  void set_on_show_inactive(base::OnceClosure callback) {
    on_show_inactive_ = std::move(callback);
  }

  std::unique_ptr<VideoOverlayWindow> CreateWindowForVideoPictureInPicture(
      VideoPictureInPictureWindowController* controller) override {
    auto window = TestOverlayWindow::Create(controller);
    if (on_show_inactive_) {
      static_cast<TestOverlayWindow*>(window.get())
          ->set_on_show_inactive(std::move(on_show_inactive_));
    }
    return window;
  }

 private:
  base::OnceClosure on_show_inactive_;
};

// Helper class with a dummy implementation of the media::mojom::MediaPlayer
// mojo interface to allow providing a valid PendingRemote to StartSession from
// inside the PictureInPictureServiceImplTest unit tests.
class PictureInPictureMediaPlayerReceiver : public media::mojom::MediaPlayer {
 public:
  mojo::PendingAssociatedRemote<media::mojom::MediaPlayer>
  BindMediaPlayerReceiverAndPassRemote() {
    // A tests could potentially call StartSession() multiple times.
    receiver_.reset();
    return receiver_.BindNewEndpointAndPassDedicatedRemote();
  }

  mojo::PendingAssociatedRemote<media::mojom::MediaPlayer>
  BindMediaPlayerReceiverAndPassRemoteForPipe() {
    receiver_.reset();
    return receiver_.BindNewEndpointAndPassRemote();
  }

  mojo::AssociatedReceiver<media::mojom::MediaPlayer>& receiver() {
    return receiver_;
  }

  // media::mojom::MediaPlayer implementation.
  void RequestPlay(bool triggered_by_user) override {}
  void RequestPause(bool triggered_by_user) override {}
  void RequestSeekForward(base::TimeDelta seek_time) override {}
  void RequestSeekBackward(base::TimeDelta seek_time) override {}
  void RequestSeekTo(base::TimeDelta seek_time) override {}
  void RequestEnterPictureInPicture(
      const std::optional<gfx::Size>& min_size) override {}
  void RequestMute(bool mute) override {}
  void SetVolumeMultiplier(double multiplier) override {}
  void SetPersistentState(bool persistent) override {}
  void SetPowerExperimentState(bool enabled) override {}
  void SetAudioSinkId(const std::string& sink_id) override {}
  void SuspendForFrameClosed() override {}
  void RequestMediaRemoting() override {}
  void RequestSaveVideoFrame() override {}
  void RequestVisibility(
      RequestVisibilityCallback request_visibility_callback) override {}
  void RecordAutoPictureInPictureInfo(
      const media::PictureInPictureEventsInfo::AutoPipInfo&
          auto_picture_in_picture_info) override {}

 private:
  mojo::AssociatedReceiver<media::mojom::MediaPlayer> receiver_{this};
};

class PictureInPictureServiceImplTest : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();

    SetBrowserClientForTesting(&browser_client_);

    TestRenderFrameHost* render_frame_host = contents()->GetPrimaryMainFrame();
    render_frame_host->InitializeRenderFrameIfNeeded();

    contents()->SetDelegate(&delegate_);

    service_impl_ = PictureInPictureServiceImpl::CreateForTesting(
        render_frame_host, service_remote_.BindNewPipeAndPassReceiver());

    surface_id_ = viz::SurfaceId(
        viz::FrameSinkId(1, 1),
        viz::LocalSurfaceId(
            11, base::UnguessableToken::CreateForTesting(0x111111, 0)));

    source_bounds_ = gfx::Rect(1, 2, 3, 4);
    window_size_ = gfx::Size(42, 42);
    show_play_pause_button_ = true;
    player_id_ = 30;

    default_immersive_options_.stereo_mode = ImmersiveStereoMode::kMono;
    default_immersive_options_.projection_type = ImmersiveProjectionType::kQuad;
  }

  void TearDown() override {
    service_impl_ = nullptr;
    service_remote_.reset();
    session_observer_receiver_.reset();
    RenderViewHostImplTestHarness::TearDown();
  }

  PictureInPictureServiceImpl& service() { return *service_impl_; }

  void ResetInitialService() {
    if (service_impl_) {
      service_impl_.ExtractAsDangling()->ResetAndDeleteThis();
    }
    service_remote_.reset();
  }

  PictureInPictureDelegate& delegate() { return delegate_; }

  PictureInPictureTestBrowserClient& browser_client() {
    return browser_client_;
  }

  const viz::SurfaceId& surface_id() const { return surface_id_; }

  const gfx::Rect& source_bounds() const { return source_bounds_; }

  const gfx::Size& window_size() const { return window_size_; }

  bool show_play_pause_button() const { return show_play_pause_button_; }

  int player_id() const { return player_id_; }

  const ImmersiveOptions& default_immersive_options() const {
    return default_immersive_options_;
  }

  mojo::PendingAssociatedRemote<media::mojom::MediaPlayer>
  BindMediaPlayerReceiverAndPassRemote() {
    return media_player_receiver_.BindMediaPlayerReceiverAndPassRemote();
  }

  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
  BindSessionObserverAndPassRemote() {
    session_observer_receiver_.reset();
    return session_observer_receiver_.BindNewPipeAndPassRemote();
  }

  void ResetMediaPlayerReceiver() { media_player_receiver_.receiver().reset(); }

  void SetVideoSpatialFormat(const media::VideoSpatialFormat& spatial_format) {
    spatial_format_ = spatial_format;
  }
  const media::VideoSpatialFormat& spatial_format() const {
    return spatial_format_;
  }

  PictureInPictureServiceImpl::StartSessionCallback BindSession(
      mojo::Remote<blink::mojom::PictureInPictureSession>& session_remote_out,
      gfx::Size& window_size_out) {
    return base::BindLambdaForTesting(
        [&session_remote_out, &window_size_out](
            mojo::PendingRemote<blink::mojom::PictureInPictureSession> remote,
            const gfx::Size& b) {
          if (remote.is_valid()) {
            session_remote_out.Bind(std::move(remote));
          }
          window_size_out = b;
        });
  }

  void EnterFullscreen() {
    // Simulate fullscreen being entered.
    std::ignore = main_test_rfh()->frame_tree_node()->UpdateUserActivationState(
        blink::mojom::UserActivationUpdateType::kNotifyActivation,
        blink::mojom::UserActivationNotificationType::kTest);
    main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                     base::DoNothing());
    ASSERT_TRUE(contents()->IsFullscreen());
  }

  VideoPictureInPictureWindowControllerImpl* GetController() {
    auto* controller =
        VideoPictureInPictureWindowControllerImpl::GetOrCreateForWebContents(
            contents());
    CHECK(controller);
    return controller;
  }

  void TestEnterImmersivePlaybackWithCustomSpatialFormat(
      const media::VideoSpatialFormat& format,
      const ImmersiveOptions& expected_options) {
    DummyPictureInPictureSessionObserver observer;
    mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
        observer_receiver(&observer);
    mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
        observer_remote;
    observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

    EnterFullscreen();

    EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
        .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

    SetVideoSpatialFormat(format);

    EXPECT_CALL(
        delegate(),
        RequestImmersivePlaybackConfirmation(
            testing::AllOf(testing::Field(&ImmersiveOptions::stereo_mode,
                                          expected_options.stereo_mode),
                           testing::Field(&ImmersiveOptions::projection_type,
                                          expected_options.projection_type)),
            _))
        .WillOnce(
            [](const ImmersiveOptions& options,
               base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
                   callback) {
              ImmersivePlaybackConfirmationResult result;
              result.status = ImmersivePlaybackConfirmationStatus::kConfirmed;
              result.options = options;
              std::move(callback).Run(std::move(result));
            });

    mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
    gfx::Size window_size_out;

    service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                           surface_id(), window_size(),
                           show_play_pause_button(), std::move(observer_remote),
                           source_bounds(),
                           /*request_immersive=*/true, spatial_format(),
                           BindSession(session_remote_out, window_size_out));

    auto* controller = GetController();
    EXPECT_TRUE(session_remote_out);
    EXPECT_TRUE(controller->active_session_for_testing());
    EXPECT_TRUE(controller->IsImmersive());
  }

 private:
  PictureInPictureTestBrowserClient browser_client_;
  testing::NiceMock<PictureInPictureDelegate> delegate_;
  mojo::Remote<blink::mojom::PictureInPictureService> service_remote_;
  // Will be deleted when the frame is destroyed.
  raw_ptr<PictureInPictureServiceImpl> service_impl_;
  // Required to pass a valid PendingRemote to StartSession() in the tests.
  PictureInPictureMediaPlayerReceiver media_player_receiver_;
  DummyPictureInPictureSessionObserver session_observer_;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      session_observer_receiver_{&session_observer_};
  viz::SurfaceId surface_id_;
  media::VideoSpatialFormat spatial_format_;
  ImmersiveOptions default_immersive_options_;
  gfx::Rect source_bounds_;
  gfx::Size window_size_;
  bool show_play_pause_button_;
  int player_id_;
};

TEST_F(PictureInPictureServiceImplTest, EnterPictureInPicture) {
  auto* controller = GetController();

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  // If Picture-in-Picture there shouldn't be an active session.
  EXPECT_FALSE(controller->active_session_for_testing());

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;

  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  EXPECT_TRUE(session_remote_out);
  EXPECT_EQ(window_size(), window_size_out);
  EXPECT_EQ(source_bounds(), controller->GetSourceBounds());

  // Picture-in-Picture media player id should not be reset when the media is
  // destroyed (e.g. video stops playing). This allows the Picture-in-Picture
  // window to continue to control the media.
  ResetMediaPlayerReceiver();
  EXPECT_TRUE(controller->active_session_for_testing());
}

TEST_F(PictureInPictureServiceImplTest, EnterPictureInPicture_NotSupported) {
  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kNotSupported));

  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  EXPECT_FALSE(GetController()->active_session_for_testing());

  // The |session_remote_out| won't be bound because the |remote| received in
  // the StartSessionCallback will be invalid due to PictureInPictureSession not
  // ever being created (meaning the the receiver won't be bound either).
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
}

TEST_F(PictureInPictureServiceImplTest, EnterImmersivePlayback) {
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  EnterFullscreen();

  EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  // Expect the delegate to confirm immersive playback with default options.
  EXPECT_CALL(delegate(), RequestImmersivePlaybackConfirmation(_, _))
      .WillOnce([](const ImmersiveOptions& default_options,
                   base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
                       callback) {
        ImmersivePlaybackConfirmationResult result;
        result.status = ImmersivePlaybackConfirmationStatus::kConfirmed;
        ImmersiveOptions options;
        options.stereo_mode = ImmersiveStereoMode::kMono;
        options.projection_type = ImmersiveProjectionType::kQuad;
        result.options = options;
        std::move(callback).Run(std::move(result));
      });

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;

  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/true, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  auto* controller = GetController();
  EXPECT_TRUE(session_remote_out);
  EXPECT_TRUE(controller->active_session_for_testing());
  EXPECT_TRUE(controller->IsImmersive());
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_HemisphereMono) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kEquirect180,
          media::VideoStereoMode::kMono,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kMono,
          ImmersiveProjectionType::kHemisphere,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_HemisphereSideBySide) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kEquirect180,
          media::VideoStereoMode::kSideBySideLeftFirst,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kSideBySide,
          ImmersiveProjectionType::kHemisphere,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_HemisphereTopBottom) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kEquirect180,
          media::VideoStereoMode::kTopBottomLeftFirst,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kTopBottom,
          ImmersiveProjectionType::kHemisphere,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_QuadMono) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kNone,
          media::VideoStereoMode::kMono,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kMono,
          ImmersiveProjectionType::kQuad,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_QuadSideBySide) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kNone,
          media::VideoStereoMode::kSideBySideLeftFirst,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kSideBySide,
          ImmersiveProjectionType::kQuad,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_QuadTopBottom) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kNone,
          media::VideoStereoMode::kTopBottomLeftFirst,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kTopBottom,
          ImmersiveProjectionType::kQuad,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_SphereMono) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kEquirect360,
          media::VideoStereoMode::kMono,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kMono,
          ImmersiveProjectionType::kSphere,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_SphereSideBySide) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kEquirect360,
          media::VideoStereoMode::kSideBySideLeftFirst,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kSideBySide,
          ImmersiveProjectionType::kSphere,
      });
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_CustomSpatialFormat_SphereTopBottom) {
  TestEnterImmersivePlaybackWithCustomSpatialFormat(
      media::VideoSpatialFormat{
          media::VideoProjectionType::kEquirect360,
          media::VideoStereoMode::kTopBottomLeftFirst,
      },
      ImmersiveOptions{
          ImmersiveStereoMode::kTopBottom,
          ImmersiveProjectionType::kSphere,
      });
}

TEST_F(PictureInPictureServiceImplTest, EnterImmersivePlayback_NotSupported) {
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  EnterFullscreen();

  EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kNotSupported));

  EXPECT_CALL(delegate(), RequestImmersivePlaybackConfirmation(_, _))
      .WillOnce([](const ImmersiveOptions& default_options,
                   base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
                       callback) {
        ImmersivePlaybackConfirmationResult result;
        result.status = ImmersivePlaybackConfirmationStatus::kConfirmed;
        ImmersiveOptions options;
        options.stereo_mode = ImmersiveStereoMode::kMono;
        options.projection_type = ImmersiveProjectionType::kQuad;
        result.options = options;
        std::move(callback).Run(std::move(result));
      });

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/true, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  auto* controller = GetController();
  EXPECT_FALSE(session_remote_out);
  EXPECT_FALSE(controller->active_session_for_testing());
  EXPECT_FALSE(controller->IsImmersive());
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_NoFullscreenFails) {
  // Page is not in fullscreen.
  ASSERT_FALSE(contents()->IsFullscreen());

  DummyPictureInPictureSessionObserver observer;
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;

  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/true, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  auto* controller = GetController();
  EXPECT_FALSE(session_remote_out);
  EXPECT_FALSE(controller->active_session_for_testing());
  EXPECT_FALSE(controller->IsImmersive());
}

TEST_F(PictureInPictureServiceImplTest, EnterImmersivePlayback_DeclinedFails) {
  DummyPictureInPictureSessionObserver observer;
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;

  EnterFullscreen();

  EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
      .WillRepeatedly(testing::Return(true));

  EXPECT_CALL(delegate(), RequestImmersivePlaybackConfirmation(_, _))
      .WillOnce([](const ImmersiveOptions& default_options,
                   base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
                       callback) {
        ImmersivePlaybackConfirmationResult result;
        result.status = ImmersivePlaybackConfirmationStatus::kDeclined;
        std::move(callback).Run(std::move(result));
      });

  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/true, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  auto* controller = GetController();
  EXPECT_FALSE(session_remote_out);
  EXPECT_FALSE(controller->active_session_for_testing());
  EXPECT_FALSE(controller->IsImmersive());
}

TEST_F(PictureInPictureServiceImplTest,
       EnterImmersivePlayback_SubsequentSessionCancelsFirst) {
  auto* controller = GetController();

  EnterFullscreen();

  EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
      .WillRepeatedly(testing::Return(true));

  // Capture the first confirmation callback.
  base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
      first_confirm_callback;
  EXPECT_CALL(delegate(), RequestImmersivePlaybackConfirmation(_, _))
      .WillOnce(
          [&first_confirm_callback](
              const ImmersiveOptions& options,
              base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
                  callback) { first_confirm_callback = std::move(callback); });

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> first_session_remote;
  gfx::Size first_window_size;
  bool first_callback_called = false;
  bool first_callback_remote_is_valid = false;

  // Start the first immersive session.
  service().StartSession(
      player_id(), BindMediaPlayerReceiverAndPassRemote(), surface_id(),
      window_size(), show_play_pause_button(), std::move(observer_remote),
      source_bounds(),
      /*request_immersive=*/true, spatial_format(),
      base::BindLambdaForTesting(
          [&first_session_remote, &first_window_size, &first_callback_called,
           &first_callback_remote_is_valid](
              mojo::PendingRemote<blink::mojom::PictureInPictureSession> remote,
              const gfx::Size& b) {
            first_callback_called = true;
            first_callback_remote_is_valid = remote.is_valid();
            if (remote.is_valid()) {
              first_session_remote.Bind(std::move(remote));
            }
            first_window_size = b;
          }));

  // The first session is pending confirmation.
  ASSERT_TRUE(first_confirm_callback);
  EXPECT_FALSE(controller->active_session_for_testing());
  EXPECT_FALSE(first_callback_called);

  // Now start a second session.
  // Starting a non-immersive session should immediately succeed and invalidate
  // the first one.
  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  DummyPictureInPictureSessionObserver observer2;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver2(&observer2);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote2;
  observer_receiver2.Bind(observer_remote2.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> second_session_remote;
  gfx::Size second_window_size;

  service().StartSession(
      player_id(), BindMediaPlayerReceiverAndPassRemote(), surface_id(),
      window_size(), show_play_pause_button(), std::move(observer_remote2),
      source_bounds(),
      /*request_immersive=*/false, spatial_format(),
      BindSession(second_session_remote, second_window_size));

  // Second session should immediately succeed.
  EXPECT_TRUE(second_session_remote);
  EXPECT_TRUE(controller->active_session_for_testing());

  // The first session callback is not called yet because the captured
  // callback (which owns the PendingSession) is still alive in the test scope.
  EXPECT_FALSE(first_callback_called);

  // Now, attempt to run the first session's confirmation callback.
  ImmersivePlaybackConfirmationResult result;
  result.status = ImmersivePlaybackConfirmationStatus::kConfirmed;
  result.options = default_immersive_options();

  std::move(first_confirm_callback).Run(std::move(result));

  // The first session should be destroyed, which runs its callback with null.
  EXPECT_TRUE(first_callback_called);
  EXPECT_FALSE(first_callback_remote_is_valid);
  EXPECT_FALSE(first_session_remote);
}

TEST_F(PictureInPictureServiceImplTest,
       StartSession_InactiveFrameRunningUnloadHandlers) {
  main_test_rfh()->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  ASSERT_FALSE(main_test_rfh()->IsActive());

  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  EXPECT_FALSE(GetController()->active_session_for_testing());
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
}

TEST_F(PictureInPictureServiceImplTest,
       StartSession_InactiveFrameInBackForwardCache) {
  main_test_rfh()->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kInBackForwardCache);
  ASSERT_FALSE(main_test_rfh()->IsActive());

  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  EXPECT_FALSE(GetController()->active_session_for_testing());
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
}

TEST_F(PictureInPictureServiceImplTest,
       StartSessionImmersive_InactiveFrameFails) {
  EnterFullscreen();

  EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
      .WillRepeatedly(testing::Return(true));

  main_test_rfh()->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  ASSERT_FALSE(main_test_rfh()->IsActive());

  // Delegate confirmation should never be requested for an inactive frame.
  EXPECT_CALL(delegate(), RequestImmersivePlaybackConfirmation(_, _)).Times(0);

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/true, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  EXPECT_FALSE(GetController()->active_session_for_testing());
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
}

TEST_F(PictureInPictureServiceImplTest,
       StartSessionImmersive_BecomesInactiveDuringConfirmationFails) {
  EnterFullscreen();

  EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
      .WillRepeatedly(testing::Return(true));

  base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
      confirm_callback;
  EXPECT_CALL(delegate(), RequestImmersivePlaybackConfirmation(_, _))
      .WillOnce(
          [&confirm_callback](
              const ImmersiveOptions& options,
              base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
                  callback) { confirm_callback = std::move(callback); });

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/true, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  ASSERT_TRUE(confirm_callback);
  EXPECT_FALSE(GetController()->active_session_for_testing());

  // Frame becomes inactive before user confirmation finishes.
  main_test_rfh()->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  ASSERT_FALSE(main_test_rfh()->IsActive());

  ImmersivePlaybackConfirmationResult result;
  result.status = ImmersivePlaybackConfirmationStatus::kConfirmed;
  result.options = default_immersive_options();

  std::move(confirm_callback).Run(std::move(result));

  EXPECT_FALSE(GetController()->active_session_for_testing());
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
}

TEST_F(PictureInPictureServiceImplTest,
       StartSession_InactiveFrameInvalidatesPendingImmersiveConfirmation) {
  EnterFullscreen();

  EXPECT_CALL(delegate(), IsImmersivePlaybackEnabled())
      .WillRepeatedly(testing::Return(true));

  base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
      confirm_callback;
  EXPECT_CALL(delegate(), RequestImmersivePlaybackConfirmation(_, _))
      .WillOnce(
          [&confirm_callback](
              const ImmersiveOptions& options,
              base::OnceCallback<void(ImmersivePlaybackConfirmationResult)>
                  callback) { confirm_callback = std::move(callback); });

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/true, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  ASSERT_TRUE(confirm_callback);

  // Now frame becomes inactive and sends another StartSession call.
  main_test_rfh()->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  ASSERT_FALSE(main_test_rfh()->IsActive());

  DummyPictureInPictureSessionObserver observer2;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver2(&observer2);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote2;
  observer_receiver2.Bind(observer_remote2.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out2;
  gfx::Size window_size_out2;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote2), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote_out2, window_size_out2));

  EXPECT_FALSE(session_remote_out2);

  // Later, the first confirmation runs, but its weak ptr was invalidated by
  // the StartSession call.
  ImmersivePlaybackConfirmationResult result;
  result.status = ImmersivePlaybackConfirmationStatus::kConfirmed;
  result.options = default_immersive_options();
  std::move(confirm_callback).Run(std::move(result));

  EXPECT_FALSE(GetController()->active_session_for_testing());
  EXPECT_FALSE(session_remote_out);
}

TEST_F(PictureInPictureServiceImplTest, Bind_BlockedByPermissionsPolicy) {
  // Create a child frame where picture-in-picture is disallowed by Permissions
  // Policy.
  network::ParsedPermissionsPolicy permissions_policy;
  permissions_policy.emplace_back(
      network::mojom::PermissionsPolicyFeature::kPictureInPicture);
  TestRenderFrameHost* child_rfh =
      main_test_rfh()->AppendChildWithPolicy("subframe", permissions_policy);
  auto navigation = NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com"), child_rfh);
  navigation->Commit();

  ASSERT_FALSE(child_rfh->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kPictureInPicture));

  base::HistogramTester histogram_tester;
  mojo::Remote<blink::mojom::PictureInPictureService> service_remote;
  child_rfh->browser_interface_broker_receiver_for_testing()
      .internal_state()
      ->impl()
      ->GetInterface(service_remote.BindNewPipeAndPassReceiver());

  EXPECT_EQ(1, child_rfh->GetProcess()->bad_msg_count());
  histogram_tester.ExpectUniqueSample(
      "Stability.BadMessageTerminated.Content",
      bad_message::BadMessageReason::
          BIBI_BIND_PICTURE_IN_PICTURE_SERVICE_BLOCKED_BY_PERMISSIONS_POLICY,
      1);
}

TEST_F(PictureInPictureServiceImplTest,
       StopClosesReceiverAndIgnoresSubsequentCalls) {
  auto* controller = GetController();
  MediaSessionImpl* media_session = MediaSessionImpl::Get(contents());

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote, window_size_out));

  ASSERT_TRUE(session_remote);
  PictureInPictureSession* session = controller->active_session_for_testing();
  ASSERT_TRUE(session);
  EXPECT_EQ(MediaPlayerId(main_test_rfh()->GetGlobalId(), player_id()),
            session->player_id());
  EXPECT_TRUE(media_session->IsSuspended());
  EXPECT_EQ(main_test_rfh(), media_session->GetRoutedFrame());

  // Updating an active session before `Stop()` should succeed and update the
  // active player id and window bounds.
  PictureInPictureMediaPlayerReceiver updated_player_receiver;
  constexpr uint32_t kUpdatedPlayerId = 31;
  const gfx::Size kUpdatedSize(64, 64);
  session_remote->Update(
      kUpdatedPlayerId,
      updated_player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), kUpdatedSize, show_play_pause_button());
  session_remote.FlushForTesting();
  const MediaPlayerId expected_updated_id(main_test_rfh()->GetGlobalId(),
                                          kUpdatedPlayerId);
  EXPECT_EQ(expected_updated_id, session->player_id());
  EXPECT_EQ(kUpdatedSize, controller->GetSize());
  EXPECT_TRUE(media_session->IsSuspended());
  EXPECT_EQ(main_test_rfh(), media_session->GetRoutedFrame());

  // Queue `Stop()` followed by `Update()` and a second `Stop()` on the session
  // remote when the delegate does not synchronously destroy the session.
  PictureInPictureMediaPlayerReceiver post_stop_player_receiver;
  bool stop_callback_called = false;
  bool second_stop_callback_called = false;
  session_remote->Stop(
      base::BindLambdaForTesting([&]() { stop_callback_called = true; }));
  constexpr uint32_t kPostStopPlayerId = 32;
  const gfx::Size kPostStopSize(128, 128);
  session_remote->Update(
      kPostStopPlayerId,
      post_stop_player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), kPostStopSize, show_play_pause_button());
  session_remote->Stop(base::BindLambdaForTesting(
      [&]() { second_stop_callback_called = true; }));
  session_remote.FlushForTesting();

  EXPECT_TRUE(stop_callback_called);
  EXPECT_FALSE(second_stop_callback_called);
  EXPECT_FALSE(session_remote.is_connected());
  ASSERT_EQ(session, controller->active_session_for_testing());
  EXPECT_EQ(expected_updated_id, session->player_id());
  EXPECT_EQ(kUpdatedSize, controller->GetSize());
  EXPECT_FALSE(media_session->IsSuspended());
  EXPECT_EQ(nullptr, media_session->GetRoutedFrame());

  // Direct `Update()` calls on the stopped session must also be ignored without
  // re-registering a player in Picture-in-Picture.
  blink::mojom::PictureInPictureSession* mojom_session = session;
  mojom_session->Update(kPostStopPlayerId,
                        BindMediaPlayerReceiverAndPassRemote(), surface_id(),
                        kPostStopSize, show_play_pause_button());
  EXPECT_EQ(expected_updated_id, session->player_id());
  EXPECT_EQ(kUpdatedSize, controller->GetSize());
  EXPECT_FALSE(media_session->IsSuspended());
  EXPECT_EQ(nullptr, media_session->GetRoutedFrame());
}

// Regression test for crbug.com/590106548: Closing a Video Picture-in-Picture
// controller while `window_->IsVisible()` is false must still end the session
// and clear `HasPictureInPictureVideo()`, including when `ExitPictureInPicture`
// triggers a re-entrant `Close()` call.
TEST_F(PictureInPictureServiceImplTest,
       CloseWhenWindowHiddenClearsPictureInPictureState) {
  auto* controller = GetController();

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         std::move(observer_remote), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote, window_size_out));

  ASSERT_TRUE(session_remote);
  ASSERT_NE(nullptr, controller->active_session_for_testing());
  ASSERT_TRUE(contents()->HasPictureInPictureVideo());
  ASSERT_NE(nullptr, controller->GetWindowForTesting());
  ASSERT_FALSE(controller->GetWindowForTesting()->IsVisible());

  EXPECT_CALL(delegate(), ExitPictureInPicture()).WillOnce([controller]() {
    controller->Close(/*should_pause_video=*/false);
  });
  controller->Close(/*should_pause_video=*/false);

  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
  EXPECT_EQ(nullptr, controller->active_session_for_testing());
}

// Regression test for crbug.com/590106548: Destroying
// `PictureInPictureServiceImpl` (e.g. on subframe detach) must clear
// `HasPictureInPictureVideo()` even when `WebContentsDelegate` does not close
// the window.
TEST_F(PictureInPictureServiceImplTest,
       ServiceDeletedClearsPictureInPictureState) {
  auto* controller = GetController();

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  NavigationSimulator::CreateRendererInitiated(GURL("https://example.com"),
                                               child_rfh)
      ->Commit();

  mojo::Remote<blink::mojom::PictureInPictureService> child_service_remote;
  PictureInPictureServiceImpl* child_service =
      PictureInPictureServiceImpl::CreateForTesting(
          child_rfh, child_service_remote.BindNewPipeAndPassReceiver());

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote;
  gfx::Size window_size_out;
  child_service->StartSession(
      player_id(), BindMediaPlayerReceiverAndPassRemote(), surface_id(),
      window_size(), show_play_pause_button(), std::move(observer_remote),
      source_bounds(), /*request_immersive=*/false, spatial_format(),
      BindSession(session_remote, window_size_out));

  ASSERT_TRUE(session_remote);
  ASSERT_TRUE(contents()->HasPictureInPictureVideo());

  child_rfh->Detach();

  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
  EXPECT_EQ(nullptr, controller->active_session_for_testing());
}

TEST_F(PictureInPictureServiceImplTest,
       CloseDuringWebContentsDestructionDoesNotCrash) {
  PictureInPictureDelegate local_delegate;
  std::unique_ptr<TestWebContents> pip_contents(
      TestWebContents::Create(browser_context(), nullptr));
  TestRenderFrameHost* rfh = pip_contents->GetPrimaryMainFrame();
  rfh->InitializeRenderFrameIfNeeded();
  pip_contents->SetDelegate(&local_delegate);

  TestRenderFrameHost* child_rfh = rfh->AppendChild("subframe");
  NavigationSimulator::CreateRendererInitiated(GURL("https://example.com"),
                                               child_rfh)
      ->Commit();

  EXPECT_CALL(local_delegate, IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(local_delegate, EnterPictureInPicture(pip_contents.get()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  mojo::Remote<blink::mojom::PictureInPictureService> local_service_remote;
  PictureInPictureServiceImpl* local_service =
      PictureInPictureServiceImpl::CreateForTesting(
          child_rfh, local_service_remote.BindNewPipeAndPassReceiver());

  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote;
  gfx::Size window_size_out;
  local_service->StartSession(
      player_id(), BindMediaPlayerReceiverAndPassRemote(), surface_id(),
      window_size(), show_play_pause_button(), std::move(observer_remote),
      source_bounds(), /*request_immersive=*/false, spatial_format(),
      BindSession(session_remote, window_size_out));

  ASSERT_TRUE(session_remote);
  auto* controller =
      VideoPictureInPictureWindowControllerImpl::GetOrCreateForWebContents(
          pip_contents.get());
  ASSERT_NE(nullptr, controller);

  EXPECT_CALL(local_delegate, ExitPictureInPicture()).WillOnce([controller]() {
    controller->Close(/*should_pause_video=*/false);
  });
  pip_contents.reset();
}

// Regression test for crbug.com/586834982 and crbug.com/586834802.
TEST_F(PictureInPictureServiceImplTest, StartSessionWithEmptyNaturalSizeFails) {
  auto* controller = GetController();

  ON_CALL(delegate(), IsPictureInPictureEnabled())
      .WillByDefault(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(_)).Times(0);

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out(100, 100);
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), gfx::Size(), show_play_pause_button(),
                         BindSessionObserverAndPassRemote(), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote_out, window_size_out));

  EXPECT_FALSE(session_remote_out);
  EXPECT_TRUE(window_size_out.IsEmpty());
  EXPECT_FALSE(controller->active_session_for_testing());
}

// Regression test for crbug.com/586834982 and crbug.com/576771786.
TEST_F(PictureInPictureServiceImplTest,
       UpdateWithEmptyNaturalSizePreservesWindowSize) {
  auto* controller = GetController();

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillRepeatedly(testing::Return(PictureInPictureResult::kSuccess));

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote;
  gfx::Size window_size_out;
  service().StartSession(player_id(), BindMediaPlayerReceiverAndPassRemote(),
                         surface_id(), window_size(), show_play_pause_button(),
                         BindSessionObserverAndPassRemote(), source_bounds(),
                         /*request_immersive=*/false, spatial_format(),
                         BindSession(session_remote, window_size_out));
  ASSERT_TRUE(session_remote);
  ASSERT_EQ(window_size(), controller->GetSize());

  auto* test_window =
      static_cast<TestOverlayWindow*>(controller->GetWindowForTesting());
  ASSERT_NE(nullptr, test_window);
  ASSERT_EQ(surface_id(), test_window->surface_id());

  const viz::SurfaceId updated_surface_id(
      viz::FrameSinkId(1, 1),
      viz::LocalSurfaceId(
          12, base::UnguessableToken::CreateForTesting(0x222222, 0)));
  PictureInPictureMediaPlayerReceiver updated_player_receiver;
  session_remote->Update(
      player_id() + 1,
      updated_player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      updated_surface_id, gfx::Size(), show_play_pause_button());
  session_remote.FlushForTesting();

  EXPECT_EQ(window_size(), controller->GetSize());
  EXPECT_EQ(updated_surface_id, test_window->surface_id());

  // Direct `EmbedSurface()` with an empty natural size must also preserve the
  // existing window size while still updating the embedded surface id.
  const viz::SurfaceId direct_surface_id(
      viz::FrameSinkId(1, 1),
      viz::LocalSurfaceId(
          13, base::UnguessableToken::CreateForTesting(0x333333, 0)));
  controller->EmbedSurface(direct_surface_id, gfx::Size());
  EXPECT_EQ(window_size(), controller->GetSize());
  EXPECT_EQ(direct_surface_id, test_window->surface_id());
}

// Regression test for crbug.com/588924705: A discarded and crashed frame must
// not start a Picture-in-Picture session (which previously made the hidden tab
// active, triggered a synchronous reload and early RFH swap, and freed
// `PictureInPictureServiceImpl` while `StartSessionInternal()` was on the
// stack).
TEST_F(PictureInPictureServiceImplTest,
       StartSession_DiscardedAndCrashedFrameDoesNotStartSession) {
  base::test::ScopedFeatureList feature_list{features::kWebContentsDiscard};
  ResetInitialService();

  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://example.com"));

  mojo::Remote<blink::mojom::PictureInPictureService> local_service_remote;
  PictureInPictureServiceImpl::Create(
      main_test_rfh(), local_service_remote.BindNewPipeAndPassReceiver());

  contents()->WasHidden();
  contents()->Discard(base::DoNothing());
  TestRenderFrameHost* discarded_rfh = main_test_rfh();
  discarded_rfh->GetProcess()->SimulateCrash();

  ASSERT_FALSE(discarded_rfh->IsRenderFrameLive());
  ASSERT_TRUE(contents()->GetController().NeedsReload());

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents())).Times(0);

  PictureInPictureMediaPlayerReceiver player_receiver;
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  bool callback_called = false;
  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out(10, 10);
  local_service_remote->StartSession(
      player_id(),
      player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), window_size(), show_play_pause_button(),
      std::move(observer_remote), source_bounds(),
      /*request_immersive=*/false, spatial_format(),
      base::BindLambdaForTesting(
          [&](mojo::PendingRemote<blink::mojom::PictureInPictureSession> remote,
              const gfx::Size& size) {
            callback_called = true;
            if (remote.is_valid()) {
              session_remote_out.Bind(std::move(remote));
            }
            window_size_out = size;
          }));
  local_service_remote.FlushForTesting();

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
  EXPECT_EQ(nullptr, GetController()->active_session_for_testing());
  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
  EXPECT_TRUE(contents()->GetController().NeedsReload());
}

// Regression test for crbug.com/588924705: A discarded frame whose renderer
// process has not exited yet must still be rejected from starting a session.
TEST_F(PictureInPictureServiceImplTest,
       StartSession_DiscardedLiveFrameDoesNotStartSession) {
  base::test::ScopedFeatureList feature_list{features::kWebContentsDiscard};
  ResetInitialService();

  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://example.com"));

  mojo::Remote<blink::mojom::PictureInPictureService> local_service_remote;
  PictureInPictureServiceImpl::Create(
      main_test_rfh(), local_service_remote.BindNewPipeAndPassReceiver());

  contents()->WasHidden();
  contents()->Discard(base::DoNothing());
  ASSERT_TRUE(main_test_rfh()->IsRenderFrameLive());
  ASSERT_TRUE(contents()->GetController().NeedsReload());

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents())).Times(0);

  PictureInPictureMediaPlayerReceiver player_receiver;
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out(10, 10);
  local_service_remote->StartSession(
      player_id(),
      player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), window_size(), show_play_pause_button(),
      std::move(observer_remote), source_bounds(),
      /*request_immersive=*/false, spatial_format(),
      BindSession(session_remote_out, window_size_out));
  local_service_remote.FlushForTesting();

  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
  EXPECT_EQ(nullptr, GetController()->active_session_for_testing());
  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
  EXPECT_TRUE(contents()->GetController().NeedsReload());
}

// Regression test for crbug.com/588924705: A crashed frame in a hidden tab that
// needs reload (even without `kWebContentsDiscard`, e.g. Android background
// crash) must not start a Picture-in-Picture session.
TEST_F(PictureInPictureServiceImplTest,
       StartSession_CrashedFrameWithNeedsReloadDoesNotStartSession) {
  ResetInitialService();

  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://example.com"));

  mojo::Remote<blink::mojom::PictureInPictureService> local_service_remote;
  PictureInPictureServiceImpl::Create(
      main_test_rfh(), local_service_remote.BindNewPipeAndPassReceiver());

  contents()->WasHidden();
  contents()->GetController().SetNeedsReload();
  main_test_rfh()->GetProcess()->SimulateCrash();
  ASSERT_FALSE(main_test_rfh()->IsRenderFrameLive());
  ASSERT_TRUE(contents()->GetController().NeedsReload());

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents())).Times(0);

  PictureInPictureMediaPlayerReceiver player_receiver;
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out(10, 10);
  local_service_remote->StartSession(
      player_id(),
      player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), window_size(), show_play_pause_button(),
      std::move(observer_remote), source_bounds(),
      /*request_immersive=*/false, spatial_format(),
      BindSession(session_remote_out, window_size_out));
  local_service_remote.FlushForTesting();

  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(gfx::Size(), window_size_out);
  EXPECT_EQ(nullptr, GetController()->active_session_for_testing());
  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
  EXPECT_TRUE(contents()->GetController().NeedsReload());
}

// Regression test for crbug.com/588924705: If an observer synchronously
// destroys the requesting frame (and `PictureInPictureServiceImpl`) during
// `Show()`, neither `VideoPictureInPictureWindowControllerImpl::StartSession()`
// nor `PictureInPictureServiceImpl::StartSessionInternal()` may use-after-free.
TEST_F(PictureInPictureServiceImplTest,
       StartSession_ServiceDeletedDuringShowDoesNotUseAfterFree) {
  class DetachFrameOnPipObserver : public WebContentsObserver {
   public:
    DetachFrameOnPipObserver(WebContents* web_contents,
                             TestRenderFrameHost* frame_to_detach)
        : WebContentsObserver(web_contents),
          frame_to_detach_(frame_to_detach) {}

    void MediaPictureInPictureChanged(bool is_picture_in_picture) override {
      if (is_picture_in_picture && frame_to_detach_) {
        frame_to_detach_.ExtractAsDangling()->Detach();
      }
    }

   private:
    raw_ptr<TestRenderFrameHost> frame_to_detach_;
  };

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  NavigationSimulator::CreateRendererInitiated(GURL("https://example.com"),
                                               child_rfh)
      ->Commit();

  mojo::Remote<blink::mojom::PictureInPictureService> child_service_remote;
  PictureInPictureServiceImpl::Create(
      child_rfh, child_service_remote.BindNewPipeAndPassReceiver());

  DetachFrameOnPipObserver detach_observer(contents(), child_rfh);

  bool observer_notified = false;
  GetController()->SetOnWindowCreatedNotifyObserversCallback(
      base::BindLambdaForTesting([&]() { observer_notified = true; }));

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillOnce(testing::Return(PictureInPictureResult::kSuccess));
  EXPECT_CALL(delegate(), ExitPictureInPicture()).Times(1);

  PictureInPictureMediaPlayerReceiver player_receiver;
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  child_service_remote->StartSession(
      player_id(),
      player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), window_size(), show_play_pause_button(),
      std::move(observer_remote), source_bounds(),
      /*request_immersive=*/false, spatial_format(),
      BindSession(session_remote_out, window_size_out));
  child_service_remote.FlushForTesting();

  EXPECT_FALSE(observer_notified);
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(nullptr, GetController()->active_session_for_testing());
  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
}

// Regression test for crbug.com/588924705: If `EnterPictureInPicture()`
// synchronously destroys the requesting frame/service, `StartSession()` must
// exit PiP and return without creating a session with a dangling service.
TEST_F(PictureInPictureServiceImplTest,
       StartSession_ServiceDeletedDuringEnterPipDoesNotUseAfterFree) {
  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  NavigationSimulator::CreateRendererInitiated(GURL("https://example.com"),
                                               child_rfh)
      ->Commit();

  mojo::Remote<blink::mojom::PictureInPictureService> child_service_remote;
  PictureInPictureServiceImpl::Create(
      child_rfh, child_service_remote.BindNewPipeAndPassReceiver());

  bool observer_notified = false;
  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillOnce([this, &child_rfh, &observer_notified]() {
        GetController()->SetOnWindowCreatedNotifyObserversCallback(
            base::BindLambdaForTesting([&]() { observer_notified = true; }));
        child_rfh->Detach();
        child_rfh = nullptr;
        return PictureInPictureResult::kSuccess;
      });
  EXPECT_CALL(delegate(), ExitPictureInPicture()).Times(1);

  PictureInPictureMediaPlayerReceiver player_receiver;
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  child_service_remote->StartSession(
      player_id(),
      player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), window_size(), show_play_pause_button(),
      std::move(observer_remote), source_bounds(),
      /*request_immersive=*/false, spatial_format(),
      BindSession(session_remote_out, window_size_out));
  child_service_remote.FlushForTesting();

  EXPECT_FALSE(observer_notified);
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(nullptr, GetController()->active_session_for_testing());
  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
}

// Regression test for crbug.com/588924705: If
// `VideoOverlayWindow::ShowInactive` synchronously destroys the requesting
// frame (and `PictureInPictureServiceImpl`), `Show()` must return without
// setting `HasPictureInPictureVideo(true)` and without use-after-free.
TEST_F(PictureInPictureServiceImplTest,
       StartSession_ServiceDeletedDuringShowInactiveDoesNotUseAfterFree) {
  class RecordPipChangedObserver : public WebContentsObserver {
   public:
    explicit RecordPipChangedObserver(WebContents* web_contents)
        : WebContentsObserver(web_contents) {}

    void MediaPictureInPictureChanged(bool is_picture_in_picture) override {
      pip_changed_called_ = true;
    }

    bool pip_changed_called() const { return pip_changed_called_; }

   private:
    bool pip_changed_called_ = false;
  };

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  NavigationSimulator::CreateRendererInitiated(GURL("https://example.com"),
                                               child_rfh)
      ->Commit();

  mojo::Remote<blink::mojom::PictureInPictureService> child_service_remote;
  PictureInPictureServiceImpl::Create(
      child_rfh, child_service_remote.BindNewPipeAndPassReceiver());

  RecordPipChangedObserver pip_observer(contents());
  browser_client().set_on_show_inactive(base::BindLambdaForTesting([&]() {
    child_rfh->Detach();
    child_rfh = nullptr;
  }));

  bool observer_notified = false;
  GetController()->SetOnWindowCreatedNotifyObserversCallback(
      base::BindLambdaForTesting([&]() { observer_notified = true; }));

  EXPECT_CALL(delegate(), IsPictureInPictureEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(delegate(), EnterPictureInPicture(contents()))
      .WillOnce(testing::Return(PictureInPictureResult::kSuccess));
  EXPECT_CALL(delegate(), ExitPictureInPicture()).Times(1);

  PictureInPictureMediaPlayerReceiver player_receiver;
  DummyPictureInPictureSessionObserver observer;
  mojo::Receiver<blink::mojom::PictureInPictureSessionObserver>
      observer_receiver(&observer);
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
      observer_remote;
  observer_receiver.Bind(observer_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::PictureInPictureSession> session_remote_out;
  gfx::Size window_size_out;
  child_service_remote->StartSession(
      player_id(),
      player_receiver.BindMediaPlayerReceiverAndPassRemoteForPipe(),
      surface_id(), window_size(), show_play_pause_button(),
      std::move(observer_remote), source_bounds(),
      /*request_immersive=*/false, spatial_format(),
      BindSession(session_remote_out, window_size_out));
  child_service_remote.FlushForTesting();

  EXPECT_FALSE(pip_observer.pip_changed_called());
  EXPECT_FALSE(observer_notified);
  EXPECT_FALSE(session_remote_out);
  EXPECT_EQ(nullptr, GetController()->active_session_for_testing());
  EXPECT_FALSE(contents()->HasPictureInPictureVideo());
}

}  // namespace content
