// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/media_web_contents_observer.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "content/browser/media/video_playback_metrics.h"
#include "content/public/browser/visibility.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "media/base/media_content_type.h"
#include "media/mojo/mojom/media_player.mojom.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/gfx/geometry/size.h"

namespace content {
namespace {

constexpr auto kContentType = media::MediaContentType::kPersistent;

class TestMediaPlayer final : public media::mojom::MediaPlayer {
 public:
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
  void RequestVisibility(
      RequestVisibilityCallback request_visibility_callback) override {}
  void RecordAutoPictureInPictureInfo(
      const media::PictureInPictureEventsInfo::AutoPipInfo&
          auto_picture_in_picture_info) override {}
  void RequestSaveVideoFrame() override {}

 private:
  mojo::AssociatedReceiver<media::mojom::MediaPlayer> receiver_{this};
};

class MediaWebContentsObserverTest : public RenderViewHostImplTestHarness {
 public:
  struct PlayerSetup {
    std::unique_ptr<TestMediaPlayer> player;
    mojo::AssociatedRemote<media::mojom::MediaPlayerObserver> observer;
    int32_t player_id;
  };

 protected:
  mojo::AssociatedRemote<media::mojom::MediaPlayerHost> SetupPlayerHost() {
    mojo::AssociatedRemote<media::mojom::MediaPlayerHost> player_host;
    contents()->media_web_contents_observer()->BindMediaPlayerHost(
        contents()->GetPrimaryMainFrame()->GetGlobalId(),
        player_host.BindNewEndpointAndPassDedicatedReceiver());
    return player_host;
  }

  auto CreateAndAddPlayer(
      mojo::AssociatedRemote<media::mojom::MediaPlayerHost>& player_host,
      int32_t player_id) -> PlayerSetup {
    PlayerSetup setup{.player = std::make_unique<TestMediaPlayer>(),
                      .player_id = player_id};
    player_host->OnMediaPlayerAdded(
        setup.player->receiver().BindNewEndpointAndPassRemote(),
        setup.observer.BindNewEndpointAndPassReceiver(), player_id);
    player_host.FlushForTesting();
    return setup;
  }

  // Overload for tests that do not care about specific IDs.
  auto CreateAndAddPlayer(
      mojo::AssociatedRemote<media::mojom::MediaPlayerHost>& player_host)
      -> PlayerSetup {
    return CreateAndAddPlayer(player_host, next_player_id_++);
  }

  void SetMediaMetadata(
      mojo::AssociatedRemote<media::mojom::MediaPlayerObserver>& observer,
      bool has_audio,
      bool has_video) {
    SetMediaMetadata(observer, has_audio, has_video, kContentType);
  }

  void SetMediaMetadata(
      mojo::AssociatedRemote<media::mojom::MediaPlayerObserver>& observer,
      bool has_audio,
      bool has_video,
      media::MediaContentType content_type) {
    observer->OnMediaMetadataChanged(has_audio, has_video, content_type);
    observer.FlushForTesting();
  }

  void PlayMedia(
      mojo::AssociatedRemote<media::mojom::MediaPlayerObserver>& observer) {
    observer->OnMediaPlaying();
    observer.FlushForTesting();
  }

  void PauseMedia(
      mojo::AssociatedRemote<media::mojom::MediaPlayerObserver>& observer,
      bool stream_ended = false) {
    observer->OnMediaPaused(stream_ended);
    observer.FlushForTesting();
  }

  void SetFullscreenStatus(
      mojo::AssociatedRemote<media::mojom::MediaPlayerObserver>& observer,
      blink::WebFullscreenVideoStatus status) {
    observer->OnMediaEffectivelyFullscreenChanged(status);
    observer.FlushForTesting();
  }

  void SetUseAudioService(
      mojo::AssociatedRemote<media::mojom::MediaPlayerObserver>& observer,
      bool uses_audio_service) {
    observer->OnUseAudioServiceChanged(uses_audio_service);
    observer.FlushForTesting();
  }

  bool IsWebContentsAudible() { return contents()->IsCurrentlyAudible(); }

  MediaPlayerId CreatePlayerId(int32_t player_id) {
    return MediaPlayerId(contents()->GetPrimaryMainFrame()->GetGlobalId(),
                         player_id);
  }

  MediaWebContentsObserver& media_web_contents_observer() {
    return *contents()->media_web_contents_observer();
  }

 private:
  int32_t next_player_id_ = 0;
};

TEST_F(MediaWebContentsObserverTest, GetCurrentlyPlayingVideoCount) {
  auto player_host = SetupPlayerHost();
  constexpr int32_t kAudioVideoPlayerId = 0;
  constexpr int32_t kVideoPlayerId = 1;
  auto audio_video_player =
      CreateAndAddPlayer(player_host, kAudioVideoPlayerId);
  auto video_player = CreateAndAddPlayer(player_host, kVideoPlayerId);

  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 0);

  SetMediaMetadata(audio_video_player.observer, /*has_audio=*/true,
                   /*has_video=*/false);
  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 0)
      << "Nothing is playing";

  PlayMedia(audio_video_player.observer);
  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 0)
      << "An audio-only player is playing";

  SetMediaMetadata(video_player.observer, /*has_audio=*/false,
                   /*has_video=*/true);
  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 0)
      << "An audio-only player is playing";

  PlayMedia(video_player.observer);
  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 1);

  SetMediaMetadata(audio_video_player.observer, /*has_audio=*/true,
                   /*has_video=*/true);
  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 2)
      << "A video track was added to an initially audio-only player";

  PauseMedia(video_player.observer);
  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 1);

  SetMediaMetadata(audio_video_player.observer, /*has_audio=*/true,
                   /*has_video=*/false);
  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 0)
      << "The video track was removed again";
}

// MediaWebContentsObserver pushes non-MediaStream playing video counts to
// VideoPlaybackMetrics, reacts to live metadata and visibility changes
// (including OCCLUDED), and clears the old sink when swapped.
TEST_F(MediaWebContentsObserverTest, PushesPlayingVideoCountToMetrics) {
  VideoPlaybackMetrics video_metrics;
  VideoPlaybackMetrics replacement_metrics;
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &MediaWebContentsObserverTest::DeleteContents, base::Unretained(this)));
  media_web_contents_observer().SetVideoPlaybackMetricsForTest(video_metrics);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  auto player_host = SetupPlayerHost();
  auto audible_player = CreateAndAddPlayer(player_host);
  auto video_only_player = CreateAndAddPlayer(player_host);
  auto audio_only_player = CreateAndAddPlayer(player_host);
  auto media_stream_player = CreateAndAddPlayer(player_host);
  auto ambient_player = CreateAndAddPlayer(player_host);

  // Audio-only, MediaStream (kOneShot), and ambient (kAmbient) are excluded.
  SetMediaMetadata(audio_only_player.observer, /*has_audio=*/true,
                   /*has_video=*/false, media::MediaContentType::kPersistent);
  PlayMedia(audio_only_player.observer);
  SetMediaMetadata(media_stream_player.observer, /*has_audio=*/true,
                   /*has_video=*/true, media::MediaContentType::kOneShot);
  PlayMedia(media_stream_player.observer);
  SetMediaMetadata(ambient_player.observer, /*has_audio=*/true,
                   /*has_video=*/true, media::MediaContentType::kAmbient);
  PlayMedia(ambient_player.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);

  // Short clip (kTransient) and regular playback (kPersistent) are counted.
  SetMediaMetadata(video_only_player.observer, /*has_audio=*/false,
                   /*has_video=*/true, media::MediaContentType::kTransient);
  PlayMedia(video_only_player.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);

  SetMediaMetadata(audible_player.observer, /*has_audio=*/true,
                   /*has_video=*/true, media::MediaContentType::kPersistent);
  PlayMedia(audible_player.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 2u);

  // Metadata changes while already playing update the count immediately.
  SetMediaMetadata(audible_player.observer, /*has_audio=*/true,
                   /*has_video=*/false, media::MediaContentType::kPersistent);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);
  SetMediaMetadata(audible_player.observer, /*has_audio=*/true,
                   /*has_video=*/true, media::MediaContentType::kPersistent);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 2u);

  // Pausing, hiding, or occluding the tab clears or reduces its contribution.
  PauseMedia(video_only_player.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);
  contents()->UpdateWebContentsVisibility(Visibility::OCCLUDED);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);

  // Swapping sinks clears the previous sink and transfers the active count.
  media_web_contents_observer().SetVideoPlaybackMetricsForTest(
      replacement_metrics);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
  EXPECT_EQ(replacement_metrics.current_total_for_testing(), 1u);

  cleanup.RunAndReset();
  EXPECT_EQ(replacement_metrics.current_total_for_testing(), 0u);
}

// Video Picture-in-Picture players remain counted while their owning
// WebContents is hidden or occluded, handle player swaps cleanly, and stop
// counting on PiP exit or Mojo disconnect.
TEST_F(MediaWebContentsObserverTest, TracksVideoPictureInPictureWhenHidden) {
  VideoPlaybackMetrics video_metrics;
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &MediaWebContentsObserverTest::DeleteContents, base::Unretained(this)));
  media_web_contents_observer().SetVideoPlaybackMetricsForTest(video_metrics);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  auto player_host = SetupPlayerHost();
  auto player1 = CreateAndAddPlayer(player_host);
  auto player2 = CreateAndAddPlayer(player_host);
  const MediaPlayerId player1_id(
      contents()->GetPrimaryMainFrame()->GetGlobalId(), player1.player_id);
  const MediaPlayerId player2_id(
      contents()->GetPrimaryMainFrame()->GetGlobalId(), player2.player_id);

  SetMediaMetadata(player1.observer, /*has_audio=*/true, /*has_video=*/true,
                   media::MediaContentType::kPersistent);
  PlayMedia(player1.observer);
  SetMediaMetadata(player2.observer, /*has_audio=*/true, /*has_video=*/true,
                   media::MediaContentType::kPersistent);
  PlayMedia(player2.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 2u);

  // Entering Video PiP on player1 while visible does not double-count it.
  media_web_contents_observer().OnPictureInPictureStateChanged(player1_id,
                                                               true);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 2u);

  // Hiding or occluding the tab keeps only the PiP player counted.
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);
  contents()->UpdateWebContentsVisibility(Visibility::OCCLUDED);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);

  // Swapping PiP to player2 preserves the count; exiting PiP clears it.
  media_web_contents_observer().OnPictureInPictureStateChanged(player1_id,
                                                               false);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
  media_web_contents_observer().OnPictureInPictureStateChanged(player2_id,
                                                               true);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);

  // A mismatched exit for another player does not clear the active PiP player.
  media_web_contents_observer().OnPictureInPictureStateChanged(player1_id,
                                                               false);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);

  // Disconnecting the PiP player clears its count even while hidden.
  player2.player->receiver().reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
}

// Players in inactive frames (e.g. BFCache), deleted child frames on a live
// WebContents, and disconnected Mojo players are excluded from
// VideoPlaybackMetrics.
TEST_F(MediaWebContentsObserverTest,
       ExcludesInactiveFramesDeletedFramesAndDisconnectedPlayers) {
  VideoPlaybackMetrics video_metrics;
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &MediaWebContentsObserverTest::DeleteContents, base::Unretained(this)));
  media_web_contents_observer().SetVideoPlaybackMetricsForTest(video_metrics);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  RenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();
  RenderFrameHostTester::For(main_rfh)->InitializeRenderFrameIfNeeded();
  RenderFrameHost* child_rfh =
      RenderFrameHostTester::For(main_rfh)->AppendChild("child");
  ASSERT_NE(child_rfh, nullptr);
  RenderFrameHostTester::For(child_rfh)->InitializeRenderFrameIfNeeded();

  auto main_player_host = SetupPlayerHost();
  mojo::AssociatedRemote<media::mojom::MediaPlayerHost> child_player_host;
  media_web_contents_observer().BindMediaPlayerHost(
      child_rfh->GetGlobalId(),
      child_player_host.BindNewEndpointAndPassDedicatedReceiver());

  auto main_player = CreateAndAddPlayer(main_player_host);
  auto child_player = CreateAndAddPlayer(child_player_host);

  SetMediaMetadata(main_player.observer, /*has_audio=*/true, /*has_video=*/true,
                   media::MediaContentType::kPersistent);
  PlayMedia(main_player.observer);
  SetMediaMetadata(child_player.observer, /*has_audio=*/true,
                   /*has_video=*/true, media::MediaContentType::kPersistent);
  PlayMedia(child_player.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 2u);

  // Deleting the child frame on a live WebContents drops its playing video.
  // Invoke RenderFrameDeleted directly while the frame is still active so
  // Detach()'s pending-deletion state change does not mask this path.
  media_web_contents_observer().RenderFrameDeleted(child_rfh);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);
  RenderFrameHostTester::For(child_rfh)->Detach();

  // Moving the main frame out of kActive (BFCache) excludes its player until
  // restored to kActive.
  main_test_rfh()->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
  main_test_rfh()->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kActive);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);

  // Disconnecting the Mojo MediaPlayer drops its playing video.
  main_player.player->receiver().reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
}

// Destroying a visible WebContents with playing videos clears its contribution
// and flushes PlayingSecondsByConcurrentCount.
TEST_F(MediaWebContentsObserverTest,
       DestroyingWebContentsFlushesPlayingSeconds) {
  base::HistogramTester histogram_tester;
  VideoPlaybackMetrics video_metrics;
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &MediaWebContentsObserverTest::DeleteContents, base::Unretained(this)));
  media_web_contents_observer().SetVideoPlaybackMetricsForTest(video_metrics);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  RenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();
  RenderFrameHostTester::For(main_rfh)->InitializeRenderFrameIfNeeded();
  RenderFrameHost* child_rfh =
      RenderFrameHostTester::For(main_rfh)->AppendChild("child");
  ASSERT_NE(child_rfh, nullptr);
  RenderFrameHostTester::For(child_rfh)->InitializeRenderFrameIfNeeded();

  auto main_player_host = SetupPlayerHost();
  mojo::AssociatedRemote<media::mojom::MediaPlayerHost> child_player_host;
  media_web_contents_observer().BindMediaPlayerHost(
      child_rfh->GetGlobalId(),
      child_player_host.BindNewEndpointAndPassDedicatedReceiver());

  auto player1 = CreateAndAddPlayer(main_player_host);
  auto player2 = CreateAndAddPlayer(child_player_host);

  SetMediaMetadata(player1.observer, /*has_audio=*/true, /*has_video=*/true,
                   media::MediaContentType::kPersistent);
  PlayMedia(player1.observer);
  SetMediaMetadata(player2.observer, /*has_audio=*/true, /*has_video=*/true,
                   media::MediaContentType::kPersistent);
  PlayMedia(player2.observer);
  task_environment()->AdvanceClock(base::Seconds(6));

  cleanup.RunAndReset();
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Media.Video.PlayingSecondsByConcurrentCount"),
              testing::ElementsAre(base::Bucket(2, 6)));
}

// Requirement test: never-composited background WebContents (e.g. Android
// offline-page loaders or extension offscreen documents) are excluded from
// VideoPlaybackMetrics even when their visibility remains VISIBLE.
TEST_F(MediaWebContentsObserverTest, ExcludesNeverCompositedWebContents) {
  WebContents::CreateParams params(browser_context());
  params.is_never_composited = true;
  SetContents(std::unique_ptr<WebContents>(TestWebContents::Create(params)));
  ASSERT_TRUE(contents()->IsNeverComposited());

  VideoPlaybackMetrics video_metrics;
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &MediaWebContentsObserverTest::DeleteContents, base::Unretained(this)));
  media_web_contents_observer().SetVideoPlaybackMetricsForTest(video_metrics);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  ASSERT_EQ(contents()->GetVisibility(), Visibility::VISIBLE);

  auto player_host = SetupPlayerHost();
  auto player = CreateAndAddPlayer(player_host);
  SetMediaMetadata(player.observer, /*has_audio=*/true, /*has_video=*/true,
                   media::MediaContentType::kPersistent);
  PlayMedia(player.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 0u);
}

// Regression test: destroying a standalone observer that never played media
// must not clear a sibling observer's active entry for the same WebContents.
TEST_F(MediaWebContentsObserverTest,
       UnusedSiblingObserverDestructionPreservesMetrics) {
  VideoPlaybackMetrics video_metrics;
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &MediaWebContentsObserverTest::DeleteContents, base::Unretained(this)));
  media_web_contents_observer().SetVideoPlaybackMetricsForTest(video_metrics);
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  auto player_host = SetupPlayerHost();
  auto player = CreateAndAddPlayer(player_host);
  SetMediaMetadata(player.observer, /*has_audio=*/true, /*has_video=*/true,
                   media::MediaContentType::kPersistent);
  PlayMedia(player.observer);
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);

  {
    MediaWebContentsObserver unused_observer(contents());
    unused_observer.SetVideoPlaybackMetricsForTest(video_metrics);
  }
  EXPECT_EQ(video_metrics.current_total_for_testing(), 1u);
}

TEST_F(MediaWebContentsObserverTest,
       HasActiveEffectivelyFullscreenVideoEarlyReturns) {
  // Test early return when no fullscreen player exists.
  EXPECT_FALSE(
      media_web_contents_observer().HasActiveEffectivelyFullscreenVideo());

  auto player_host = SetupPlayerHost();
  constexpr int32_t kVideoPlayerId = 0;
  auto video_player = CreateAndAddPlayer(player_host, kVideoPlayerId);

  SetFullscreenStatus(
      video_player.observer,
      blink::WebFullscreenVideoStatus::kFullscreenAndPictureInPictureEnabled);

  // Should return false when player is fullscreen but web contents is not.
  EXPECT_FALSE(
      media_web_contents_observer().HasActiveEffectivelyFullscreenVideo());
}

TEST_F(MediaWebContentsObserverTest, FullscreenVideoPlayerIdAndPipPermission) {
  // Initially no fullscreen player.
  EXPECT_FALSE(media_web_contents_observer()
                   .GetFullscreenVideoMediaPlayerId()
                   .has_value());

  auto player_host = SetupPlayerHost();
  constexpr int32_t kVideoPlayerId = 42;
  auto video_player = CreateAndAddPlayer(player_host, kVideoPlayerId);

  // Enter fullscreen with PiP enabled.
  SetFullscreenStatus(
      video_player.observer,
      blink::WebFullscreenVideoStatus::kFullscreenAndPictureInPictureEnabled);

  EXPECT_TRUE(media_web_contents_observer()
                  .GetFullscreenVideoMediaPlayerId()
                  .has_value());
  EXPECT_EQ(media_web_contents_observer()
                .GetFullscreenVideoMediaPlayerId()
                ->player_id,
            kVideoPlayerId);
  EXPECT_TRUE(media_web_contents_observer()
                  .IsPictureInPictureAllowedForFullscreenVideo());

  // Change to PiP disabled.
  SetFullscreenStatus(
      video_player.observer,
      blink::WebFullscreenVideoStatus::kFullscreenAndPictureInPictureDisabled);

  EXPECT_TRUE(media_web_contents_observer()
                  .GetFullscreenVideoMediaPlayerId()
                  .has_value());
  EXPECT_FALSE(media_web_contents_observer()
                   .IsPictureInPictureAllowedForFullscreenVideo());

  // Exit fullscreen.
  SetFullscreenStatus(
      video_player.observer,
      blink::WebFullscreenVideoStatus::kNotEffectivelyFullscreen);

  EXPECT_FALSE(media_web_contents_observer()
                   .GetFullscreenVideoMediaPlayerId()
                   .has_value());
}

TEST_F(MediaWebContentsObserverTest, RequestPersistentVideoStateInvariant) {
  // Early return when no fullscreen player exists.
  EXPECT_FALSE(media_web_contents_observer()
                   .GetFullscreenVideoMediaPlayerId()
                   .has_value());
  media_web_contents_observer().RequestPersistentVideo(true);
  EXPECT_FALSE(media_web_contents_observer()
                   .GetFullscreenVideoMediaPlayerId()
                   .has_value());

  auto player_host = SetupPlayerHost();
  constexpr int32_t kVideoPlayerId = 0;
  auto video_player = CreateAndAddPlayer(player_host, kVideoPlayerId);

  SetFullscreenStatus(
      video_player.observer,
      blink::WebFullscreenVideoStatus::kFullscreenAndPictureInPictureEnabled);

  EXPECT_TRUE(media_web_contents_observer()
                  .GetFullscreenVideoMediaPlayerId()
                  .has_value());
  EXPECT_EQ(media_web_contents_observer()
                .GetFullscreenVideoMediaPlayerId()
                ->player_id,
            kVideoPlayerId);

  // Send persistent state change.
  media_web_contents_observer().RequestPersistentVideo(false);

  EXPECT_TRUE(media_web_contents_observer()
                  .GetFullscreenVideoMediaPlayerId()
                  .has_value());
  EXPECT_EQ(media_web_contents_observer()
                .GetFullscreenVideoMediaPlayerId()
                ->player_id,
            kVideoPlayerId);

  SetFullscreenStatus(
      video_player.observer,
      blink::WebFullscreenVideoStatus::kNotEffectivelyFullscreen);

  EXPECT_FALSE(media_web_contents_observer()
                   .GetFullscreenVideoMediaPlayerId()
                   .has_value());

  // Early return again when no fullscreen player exists.
  media_web_contents_observer().RequestPersistentVideo(true);
  EXPECT_FALSE(media_web_contents_observer()
                   .GetFullscreenVideoMediaPlayerId()
                   .has_value());
}

TEST_F(MediaWebContentsObserverTest, PlayerStartStopNotifications) {
  auto player_host = SetupPlayerHost();
  constexpr int32_t kTestPlayerId = 123;
  auto test_player = CreateAndAddPlayer(player_host, kTestPlayerId);
  auto player_id = CreatePlayerId(test_player.player_id);

  // Audio player setup to trigger audio stream monitor registration.
  SetMediaMetadata(test_player.observer, /*has_audio=*/true,
                   /*has_video=*/false);

  PlayMedia(test_player.observer);

  EXPECT_TRUE(media_web_contents_observer().IsPlayerActive(player_id));

  PauseMedia(test_player.observer);
  EXPECT_FALSE(media_web_contents_observer().IsPlayerActive(player_id));
}

TEST_F(MediaWebContentsObserverTest, PlayerPausedWithStreamEnded) {
  auto player_host = SetupPlayerHost();
  constexpr int32_t kTestPlayerId = 456;
  auto test_player = CreateAndAddPlayer(player_host, kTestPlayerId);
  auto player_id = CreatePlayerId(test_player.player_id);

  SetMediaMetadata(test_player.observer, /*has_audio=*/true,
                   /*has_video=*/false);

  PlayMedia(test_player.observer);
  EXPECT_TRUE(media_web_contents_observer().IsPlayerActive(player_id));

  // Test pause with stream ended.
  PauseMedia(test_player.observer, /*stream_ended=*/true);
  EXPECT_FALSE(media_web_contents_observer().IsPlayerActive(player_id));
}

TEST_F(MediaWebContentsObserverTest, StandardPlaybackNoAuthorization) {
  auto player_host = SetupPlayerHost();
  auto player = CreateAndAddPlayer(player_host);

  SetMediaMetadata(player.observer, /*has_audio=*/true, /*has_video=*/false);
  SetUseAudioService(player.observer, true);
  PlayMedia(player.observer);

  // Verify that standard playback (via audio service) does not trigger
  // `RegisterAudibleClient`, so the `WebContents` remains non-audible.
  EXPECT_FALSE(IsWebContentsAudible());
}

TEST_F(MediaWebContentsObserverTest, UnauthorizedBypassDenied) {
  auto player_host = SetupPlayerHost();
  auto player = CreateAndAddPlayer(player_host);

  SetMediaMetadata(player.observer, /*has_audio=*/true, /*has_video=*/false);

  // Renderer claims it's audible but bypassing the audio service.
  // Without a `MediaFoundationRenderer`, this should be rejected.
  SetUseAudioService(player.observer, false);
  PlayMedia(player.observer);

  EXPECT_FALSE(IsWebContentsAudible());
}

TEST_F(MediaWebContentsObserverTest, AuthorizedBypassAllowed) {
  auto player_host = SetupPlayerHost();
  auto player = CreateAndAddPlayer(player_host);

  // Simulate audibility bypass authorization for the document.
  auto grant =
      AudibilityBypassTracker::AddGrant(contents()->GetPrimaryMainFrame());

  SetMediaMetadata(player.observer, /*has_audio=*/true, /*has_video=*/false);

  // Renderer claims it's audible but bypassing the audio service.
  // Since we authorized it, this should be allowed.
  SetUseAudioService(player.observer, false);
  PlayMedia(player.observer);

  EXPECT_TRUE(IsWebContentsAudible());
}

TEST_F(MediaWebContentsObserverTest, AuthorizationIsFrameScoped) {
  auto main_player_host = SetupPlayerHost();
  auto main_player = CreateAndAddPlayer(main_player_host);

  // Create a child frame.
  RenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();
  RenderFrameHostTester::For(main_rfh)->InitializeRenderFrameIfNeeded();
  RenderFrameHost* child_rfh =
      RenderFrameHostTester::For(main_rfh)->AppendChild("child");
  ASSERT_NE(child_rfh, nullptr);
  RenderFrameHostTester::For(child_rfh)->InitializeRenderFrameIfNeeded();

  mojo::AssociatedRemote<media::mojom::MediaPlayerHost> child_player_host;
  contents()->media_web_contents_observer()->BindMediaPlayerHost(
      child_rfh->GetGlobalId(),
      child_player_host.BindNewEndpointAndPassDedicatedReceiver());

  auto child_player = CreateAndAddPlayer(child_player_host);

  // Authorize only the main frame.
  auto grant = AudibilityBypassTracker::AddGrant(main_rfh);

  // Child frame attempts bypass.
  SetMediaMetadata(child_player.observer, /*has_audio=*/true,
                   /*has_video=*/false);
  SetUseAudioService(child_player.observer, false);
  PlayMedia(child_player.observer);

  // Should be denied because authorization is not inherited.
  EXPECT_FALSE(IsWebContentsAudible());

  // Main frame attempts bypass.
  SetMediaMetadata(main_player.observer, /*has_audio=*/true,
                   /*has_video=*/false);
  SetUseAudioService(main_player.observer, false);
  PlayMedia(main_player.observer);

  // Should be allowed.
  EXPECT_TRUE(IsWebContentsAudible());
}

TEST_F(MediaWebContentsObserverTest,
       AudibilityBypassAuthorizationTiedToSpecificPlayer) {
  auto player_host = SetupPlayerHost();
  auto original_player = CreateAndAddPlayer(player_host);

  // Simulate MediaFoundationRenderer creation grant.
  auto grant =
      AudibilityBypassTracker::AddGrant(contents()->GetPrimaryMainFrame());

  // Original player claims the grant successfully.
  SetMediaMetadata(original_player.observer, true, false);
  SetUseAudioService(original_player.observer, false);
  PlayMedia(original_player.observer);

  EXPECT_TRUE(IsWebContentsAudible());

  // Original player disconnects, relinquishing its grant/authority.
  original_player.observer.reset();
  original_player.player.reset();
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(IsWebContentsAudible());

  // A later spoofed player attempts to claim a bypass using the original
  // document context.
  auto later_player = CreateAndAddPlayer(player_host);
  SetMediaMetadata(later_player.observer, true, false);
  SetUseAudioService(later_player.observer, false);
  PlayMedia(later_player.observer);

  // The later player should not be able to reuse the audibility bypass grant.
  EXPECT_FALSE(IsWebContentsAudible());
}

// Ensure the tracking counter mechanism works when multiple grants are given
// and consumed.
TEST_F(MediaWebContentsObserverTest,
       AudibilityBypassAuthorizationMultipleGrants) {
  auto player_host = SetupPlayerHost();

  // Simulate two MediaFoundationRenderer creation grants.
  auto grant1 =
      AudibilityBypassTracker::AddGrant(contents()->GetPrimaryMainFrame());
  auto grant2 =
      AudibilityBypassTracker::AddGrant(contents()->GetPrimaryMainFrame());

  auto player1 = CreateAndAddPlayer(player_host);
  auto player2 = CreateAndAddPlayer(player_host);
  auto player3 = CreateAndAddPlayer(player_host);

  // Player 1 claims the first grant successfully.
  SetMediaMetadata(player1.observer, true, false);
  SetUseAudioService(player1.observer, false);
  PlayMedia(player1.observer);
  EXPECT_TRUE(IsWebContentsAudible());

  // Pause Player 1 so we can verify Player 2 independently.
  PauseMedia(player1.observer);
  EXPECT_FALSE(IsWebContentsAudible());

  // Player 2 claims the second grant successfully.
  SetMediaMetadata(player2.observer, true, false);
  SetUseAudioService(player2.observer, false);
  PlayMedia(player2.observer);
  EXPECT_TRUE(IsWebContentsAudible());

  PauseMedia(player2.observer);
  EXPECT_FALSE(IsWebContentsAudible());

  // Player 3 attempts to claim a grant, but none are left.
  SetMediaMetadata(player3.observer, true, false);
  SetUseAudioService(player3.observer, false);
  PlayMedia(player3.observer);
  EXPECT_FALSE(IsWebContentsAudible());
}

// This test reproduces the issue where an attacker can mint bypass grants.
// By creating grants and then disconnecting the pipe, the grant should be
// automatically revoked, preventing the bypass from being exploited.
TEST_F(MediaWebContentsObserverTest, GrantRevokedOnDisconnect) {
  RenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  MediaPlayerId player_id(rfh->GetGlobalId(), 1);

  // Simulate a compromised renderer requesting MediaFoundationRenderer
  // creation, which mints a new bypass grant.
  auto grant = AudibilityBypassTracker::AddGrant(rfh);

  // The player can successfully claim the grant.
  EXPECT_TRUE(AudibilityBypassTracker::ClaimGrant(player_id));

  // In the exploit scenario, the attacker disconnects the dummy Mojo pipe
  // but attempts to continue using the grant.
  // With the fix, the disconnection automatically calls RevokeGrant.
  grant.RunAndReset();

  // After revocation, the player should be unregistered from the bypass
  // authorization. Next time it tries to claim, it should fail.
  AudibilityBypassTracker::ReleaseGrant(player_id);
  EXPECT_FALSE(AudibilityBypassTracker::ClaimGrant(player_id));
}

class ReentrantFrameDetacherObserver : public WebContentsObserver {
 public:
  ReentrantFrameDetacherObserver(WebContents* web_contents,
                                 RenderFrameHost* frame_to_detach)
      : WebContentsObserver(web_contents), frame_to_detach_(frame_to_detach) {}

  void MediaStoppedPlaying(
      const MediaPlayerInfo& video_type,
      const MediaPlayerId& id,
      WebContentsObserver::MediaStoppedReason reason) override {
    if (frame_to_detach_) {
      RenderFrameHost* rfh = frame_to_detach_.ExtractAsDangling();
      RenderFrameHostTester::For(rfh)->Detach();
    }
  }

 private:
  raw_ptr<RenderFrameHost> frame_to_detach_;
};

TEST_F(MediaWebContentsObserverTest,
       ReentrantRenderFrameDeletedDuringPlayerInfoDestruction) {
  RenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();
  RenderFrameHostTester::For(main_rfh)->InitializeRenderFrameIfNeeded();

  RenderFrameHost* child_a =
      RenderFrameHostTester::For(main_rfh)->AppendChild("child_a");
  ASSERT_NE(child_a, nullptr);
  RenderFrameHostTester::For(child_a)->InitializeRenderFrameIfNeeded();

  RenderFrameHost* child_b =
      RenderFrameHostTester::For(main_rfh)->AppendChild("child_b");
  ASSERT_NE(child_b, nullptr);
  RenderFrameHostTester::For(child_b)->InitializeRenderFrameIfNeeded();

  // Ensure child_a sorts before child_b in player_info_map_.
  ASSERT_LT(child_a->GetGlobalId(), child_b->GetGlobalId());

  mojo::AssociatedRemote<media::mojom::MediaPlayerHost> host_a;
  contents()->media_web_contents_observer()->BindMediaPlayerHost(
      child_a->GetGlobalId(), host_a.BindNewEndpointAndPassDedicatedReceiver());
  auto player_a = CreateAndAddPlayer(host_a, 1);
  SetMediaMetadata(player_a.observer, /*has_audio=*/true, /*has_video=*/true);

  mojo::AssociatedRemote<media::mojom::MediaPlayerHost> host_b;
  contents()->media_web_contents_observer()->BindMediaPlayerHost(
      child_b->GetGlobalId(), host_b.BindNewEndpointAndPassDedicatedReceiver());
  auto player_b = CreateAndAddPlayer(host_b, 1);
  SetMediaMetadata(player_b.observer, /*has_audio=*/true, /*has_video=*/true);
  PlayMedia(player_b.observer);

  // When child_b is deleted, ~PlayerInfo() for player_b synchronously calls
  // WebContentsObserver::MediaStoppedPlaying(). If an observer detaches
  // child_a during that callback, RenderFrameDeleted(child_a) is re-entered
  // while the outer RenderFrameDeleted(child_b) loop holds a live iterator.
  ReentrantFrameDetacherObserver detacher(contents(), child_a);
  RenderFrameHostTester::For(child_b)->Detach();

  EXPECT_EQ(media_web_contents_observer().GetCurrentlyPlayingVideoCount(), 0);
}

}  // namespace
}  // namespace content
