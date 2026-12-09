// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/media_control_tool.h"

#include <algorithm>

#include "base/test/run_until.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/media_control_tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/media_session.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/media_start_stop_observer.h"
#include "services/media_session/public/mojom/media_session.mojom.h"

namespace actor {

namespace {

class ActorMediaControlToolBrowserTest : public ActorToolsTest {
 public:
  ActorMediaControlToolBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicActor},
        /*disabled_features=*/{});
  }
  ~ActorMediaControlToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void NavigateToMediaPageAndWaitForMetadata() {
    const GURL url =
        embedded_https_test_server().GetURL("example.com", "/actor/media.html");
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
    ASSERT_TRUE(WaitForLoadStop(web_contents()));
    ASSERT_EQ(true,
              content::EvalJs(
                  web_contents(),
                  "video.readyState >= HTMLMediaElement.HAVE_METADATA || "
                  "new Promise(resolve => video.addEventListener("
                  "'loadedmetadata', () => resolve(true), {once: true}))"));
  }

  void NavigateToMediaPagePlayAndPause() {
    const GURL url =
        embedded_https_test_server().GetURL("example.com", "/actor/media.html");
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
    ASSERT_TRUE(WaitForLoadStop(web_contents()));

    // Start playback to initialize media session.
    ASSERT_TRUE(content::ExecJs(web_contents(), "play()"));
    ASSERT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));

    // Pause it so the currentTime doesn't drift during seek.
    ASSERT_TRUE(content::ExecJs(web_contents(), "video.pause()"));
    ASSERT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('pause')"));
    WaitForMediaSessionPosition();
  }

  void WaitForInactiveMediaSession() {
    ASSERT_TRUE(base::test::RunUntil([&] {
      return content::MediaSession::GetIfExists(web_contents()) != nullptr;
    }));
    ASSERT_EQ(media_session::mojom::MediaSessionInfo::SessionState::kInactive,
              content::MediaSession::GetIfExists(web_contents())
                  ->GetMediaSessionInfoSync()
                  ->state);
  }

  void WaitForMediaSessionAction(
      media_session::mojom::MediaSessionAction action) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      auto* media_session = content::MediaSession::GetIfExists(web_contents());
      return media_session &&
             std::ranges::contains(media_session->GetMediaSessionActionsSync(),
                                   action);
    }));
  }

  void WaitForMediaSessionPosition() {
    ASSERT_TRUE(base::test::RunUntil([&] {
      auto* media_session = content::MediaSession::GetIfExists(web_contents());
      return media_session &&
             media_session->GetMediaSessionPosition().has_value();
    }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest, NoMedia) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));

  ActResultFuture result;
  std::unique_ptr<ToolRequest> request = MakePauseMediaRequest(*active_tab());
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kMediaControlNoMedia);
}

IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest, PauseAndPlayMedia) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/media.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));

  // Start playback.
  ASSERT_TRUE(content::ExecJs(web_contents(), "play()"));

  // Pause the media.
  ActResultFuture pause_result;
  std::unique_ptr<ToolRequest> pause_request =
      MakePauseMediaRequest(*active_tab());
  actor_task().Act(ToRequestList(pause_request), pause_result.GetCallback());
  ExpectOkResult(pause_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('pause')"));

  // Play the media.
  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request =
      MakePlayMediaRequest(*active_tab());
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectOkResult(play_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
}

// Regression test for crbug.com/584855570: media paused by the user through the
// page must be resumable by a play request attributed to the user.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       UserPlayMediaPausedByContent) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/media.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));

  // Start playback, then pause from the page, as a user clicking the video's
  // pause button would.
  {
    content::MediaStartStopObserver start_observer(
        web_contents(), content::MediaStartStopObserver::Type::kStart);
    ASSERT_TRUE(content::ExecJs(web_contents(), "play()"));
    start_observer.Wait();
  }
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
  {
    content::MediaStartStopObserver stop_observer(
        web_contents(), content::MediaStartStopObserver::Type::kStop);
    ASSERT_TRUE(content::ExecJs(web_contents(), "video.pause()"));
    stop_observer.Wait();
  }
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('pause')"));

  // Play the media with the tool.
  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request = MakePlayMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kUI);
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectOkResult(play_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
}

// A `kSystem` play request cannot resume media that was paused by the page, so
// it reports an error instead of returning a false success.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       SystemPlayMediaPausedByContentReturnsError) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/media.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));

  {
    content::MediaStartStopObserver start_observer(
        web_contents(), content::MediaStartStopObserver::Type::kStart);
    ASSERT_TRUE(content::ExecJs(web_contents(), "video.loop = true; play();"));
    start_observer.Wait();
  }
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
  {
    content::MediaStartStopObserver stop_observer(
        web_contents(), content::MediaStartStopObserver::Type::kStop);
    ASSERT_TRUE(content::ExecJs(web_contents(), "video.pause()"));
    stop_observer.Wait();
  }
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('pause')"));

  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request =
      MakePlayMediaRequest(*active_tab());
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectErrorResult(play_result,
                    mojom::ActionResultCode::kMediaControlCannotResume);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "video.paused"));
}

// A `kUI` play request on page-paused media with a MediaSession play handler
// routes asynchronously to the handler (leaving state `kSuspended` briefly)
// and must still succeed.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       UserPlayMediaPausedByContentWithPageHandler) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/media.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));

  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "video.loop = true;"
      "navigator.mediaSession.setActionHandler('play', () => video.play());"));
  WaitForMediaSessionAction(media_session::mojom::MediaSessionAction::kPlay);

  {
    content::MediaStartStopObserver start_observer(
        web_contents(), content::MediaStartStopObserver::Type::kStart);
    ASSERT_TRUE(content::ExecJs(web_contents(), "play()"));
    start_observer.Wait();
  }
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
  {
    content::MediaStartStopObserver stop_observer(
        web_contents(), content::MediaStartStopObserver::Type::kStop);
    ASSERT_TRUE(content::ExecJs(web_contents(), "video.pause()"));
    stop_observer.Wait();
  }
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('pause')"));

  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request = MakePlayMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kUI);
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectOkResult(play_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
}

// A user-attributed pause followed by a user-attributed play resumes playback.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       UserPauseAndPlayMedia) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/media.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));

  ASSERT_TRUE(content::ExecJs(web_contents(), "play()"));
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));

  ActResultFuture pause_result;
  std::unique_ptr<ToolRequest> pause_request = MakePauseMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kUI);
  actor_task().Act(ToRequestList(pause_request), pause_result.GetCallback());
  ExpectOkResult(pause_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('pause')"));

  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request = MakePlayMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kUI);
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectOkResult(play_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
}

IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest, SeekMediaSuccess) {
  NavigateToMediaPagePlayAndPause();

  // Seek the media.
  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      MakeSeekMediaRequest(*active_tab(), base::Milliseconds(1000));
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForSeek(1.0)"));
  EXPECT_EQ(
      1.0,
      content::EvalJs(web_contents(), "video.currentTime").ExtractDouble());
}

// The media session doesn't track muted players, so a pause request can't
// control muted autoplay media and reports an error instead of a false success.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       PauseMediaMutedAutoplayReturnsError) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/media.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(WaitForLoadStop(web_contents()));

  ASSERT_TRUE(content::ExecJs(
      web_contents(), "video.loop = true; video.muted = true; play();"));
  ASSERT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
  WaitForInactiveMediaSession();

  ActResultFuture pause_result;
  std::unique_ptr<ToolRequest> pause_request = MakePauseMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kUI);
  actor_task().Act(ToRequestList(pause_request), pause_result.GetCallback());
  ExpectErrorResult(pause_result,
                    mojom::ActionResultCode::kMediaControlNoMedia);
  EXPECT_EQ(false, content::EvalJs(web_contents(), "video.paused"));
}

// The media session doesn't track media that hasn't started, so a play request
// reports an error instead of a false success.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       PlayMediaNeverPlayedReturnsError) {
  NavigateToMediaPageAndWaitForMetadata();
  ASSERT_EQ(true, content::EvalJs(web_contents(), "video.paused"));
  WaitForInactiveMediaSession();

  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request = MakePlayMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kUI);
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectErrorResult(play_result, mojom::ActionResultCode::kMediaControlNoMedia);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "video.paused"));
}

// When the page has a MediaSession play handler, a `kUI` play request on media
// that hasn't started is routed to that handler.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       UserPlayMediaNeverPlayedRoutesToPageHandler) {
  NavigateToMediaPageAndWaitForMetadata();
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "video.loop = true;"
      "navigator.mediaSession.setActionHandler('play', () => video.play());"));
  ASSERT_EQ(true, content::EvalJs(web_contents(), "video.paused"));
  WaitForMediaSessionAction(media_session::mojom::MediaSessionAction::kPlay);
  WaitForInactiveMediaSession();

  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request = MakePlayMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kUI);
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectOkResult(play_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForEvent('play')"));
}

// A `kSystem` play request does not start media that hasn't played even when
// the page registers a MediaSession play handler.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       SystemPlayMediaNeverPlayedWithPageHandlerReturnsError) {
  NavigateToMediaPageAndWaitForMetadata();
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "video.loop = true;"
      "navigator.mediaSession.setActionHandler('play', () => video.play());"));
  ASSERT_EQ(true, content::EvalJs(web_contents(), "video.paused"));
  WaitForMediaSessionAction(media_session::mojom::MediaSessionAction::kPlay);
  WaitForInactiveMediaSession();

  ActResultFuture play_result;
  std::unique_ptr<ToolRequest> play_request = MakePlayMediaRequest(
      *active_tab(), content::MediaSession::SuspendType::kSystem);
  actor_task().Act(ToRequestList(play_request), play_result.GetCallback());
  ExpectErrorResult(play_result, mojom::ActionResultCode::kMediaControlNoMedia);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "video.paused"));
}

// The media session doesn't track media that hasn't started, so a seek request
// reports an error when the page has no seekto handler.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       SeekMediaNeverPlayedReturnsError) {
  NavigateToMediaPageAndWaitForMetadata();
  ASSERT_EQ(true, content::EvalJs(web_contents(), "video.paused"));
  WaitForInactiveMediaSession();

  ActResultFuture seek_result;
  std::unique_ptr<ToolRequest> seek_request =
      MakeSeekMediaRequest(*active_tab(), base::Milliseconds(1000));
  actor_task().Act(ToRequestList(seek_request), seek_result.GetCallback());
  ExpectErrorResult(seek_result, mojom::ActionResultCode::kMediaControlNoMedia);
  EXPECT_EQ(
      0.0,
      content::EvalJs(web_contents(), "video.currentTime").ExtractDouble());
}

// Even with a MediaSession seekto handler, a seek request reports an error
// when no media has started and no position state is published.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       SeekMediaNeverPlayedWithoutPositionReturnsError) {
  NavigateToMediaPageAndWaitForMetadata();
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "navigator.mediaSession.setActionHandler('seekto', (details) => {"
      "  video.currentTime = details.seekTime;"
      "});"));
  WaitForMediaSessionAction(media_session::mojom::MediaSessionAction::kSeekTo);
  WaitForInactiveMediaSession();
  ASSERT_FALSE(content::MediaSession::GetIfExists(web_contents())
                   ->GetMediaSessionPosition()
                   .has_value());

  ActResultFuture seek_result;
  std::unique_ptr<ToolRequest> seek_request =
      MakeSeekMediaRequest(*active_tab(), base::Milliseconds(1000));
  actor_task().Act(ToRequestList(seek_request), seek_result.GetCallback());
  ExpectErrorResult(seek_result, mojom::ActionResultCode::kMediaControlNoMedia);
  EXPECT_EQ(
      0.0,
      content::EvalJs(web_contents(), "video.currentTime").ExtractDouble());
}

// When the page has a MediaSession seekto handler and position state, a seek
// request on media that hasn't started is routed to that handler.
IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       SeekMediaNeverPlayedRoutesToPageHandler) {
  NavigateToMediaPageAndWaitForMetadata();
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "navigator.mediaSession.setPositionState("
      "    {duration: video.duration, playbackRate: 1.0, position: 0.0});"
      "navigator.mediaSession.setActionHandler('seekto', (details) => {"
      "  video.currentTime = details.seekTime;"
      "});"));
  WaitForMediaSessionAction(media_session::mojom::MediaSessionAction::kSeekTo);
  WaitForMediaSessionPosition();
  WaitForInactiveMediaSession();

  ActResultFuture seek_result;
  std::unique_ptr<ToolRequest> seek_request =
      MakeSeekMediaRequest(*active_tab(), base::Milliseconds(1000));
  actor_task().Act(ToRequestList(seek_request), seek_result.GetCallback());
  ExpectOkResult(seek_result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "waitForSeek(1.0)"));
  EXPECT_EQ(
      1.0,
      content::EvalJs(web_contents(), "video.currentTime").ExtractDouble());
}

IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       SeekToNegativeTimeFails) {
  NavigateToMediaPagePlayAndPause();

  // Start at a non-zero position so a clamped negative seek would be visible.
  ASSERT_TRUE(content::ExecJs(web_contents(), "video.currentTime = 1.0;"));
  ASSERT_EQ(true, content::EvalJs(web_contents(), "waitForSeek(1.0)"));

  // Seek the media.
  ActResultFuture result;
  std::unique_ptr<ToolRequest> request_negative_time =
      MakeSeekMediaRequest(*active_tab(), base::Milliseconds(-1000));
  actor_task().Act(ToRequestList(request_negative_time), result.GetCallback());
  // Times out of bounds should fail.
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kMediaSeekToTimeOutOfBounds);
  EXPECT_EQ(
      1.0,
      content::EvalJs(web_contents(), "video.currentTime").ExtractDouble());
}

IN_PROC_BROWSER_TEST_F(ActorMediaControlToolBrowserTest,
                       SeekToUnreachableTimeFails) {
  NavigateToMediaPagePlayAndPause();
  const double initial_time =
      content::EvalJs(web_contents(), "video.currentTime").ExtractDouble();

  // Seek the media.
  ActResultFuture result;
  std::unique_ptr<ToolRequest> request_unreachable =
      MakeSeekMediaRequest(*active_tab(), base::Milliseconds(10000));
  actor_task().Act(ToRequestList(request_unreachable), result.GetCallback());
  // Times out of bounds should fail.
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kMediaSeekToTimeOutOfBounds);
  EXPECT_EQ(
      initial_time,
      content::EvalJs(web_contents(), "video.currentTime").ExtractDouble());
}

}  // namespace
}  // namespace actor
