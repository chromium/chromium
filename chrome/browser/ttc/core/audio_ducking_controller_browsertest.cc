// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/audio_ducking_controller.h"

#include <memory>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/ttc_core_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/media_session_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/media_session/public/cpp/test/audio_focus_test_util.h"
#include "services/media_session/public/mojom/audio_focus.mojom.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using media_session::mojom::MediaSessionInfo;

class AudioDuckingControllerBrowserTestBase : public TtcCoreBrowserTestBase {
 public:
  AudioDuckingControllerBrowserTestBase() = default;
  ~AudioDuckingControllerBrowserTestBase() override = default;

  void NavigateAndPlayVideo() {
    ASSERT_TRUE(content::NavigateToURL(
        web_contents(),
        embedded_test_server()->GetURL("/media/bigbuck-player.html")));

    mojo::Remote<media_session::mojom::AudioFocusManager> audio_focus_remote;
    content::GetMediaSessionService().BindAudioFocusManager(
        audio_focus_remote.BindNewPipeAndPassReceiver());
    media_session::test::TestAudioFocusObserver observer;
    audio_focus_remote->AddObserver(observer.BindNewPipeAndPassRemote());
    base::test::TestFuture<void> add_observer_flush;
    audio_focus_remote->FlushForTesting(add_observer_flush.GetCallback());
    ASSERT_TRUE(add_observer_flush.Wait());

    web_contents()
        ->GetPrimaryMainFrame()
        ->ExecuteJavaScriptWithUserGestureForTests(
            u"const v = document.getElementsByTagName('video')[0];"
            u"v.loop = true; v.play();",
            base::NullCallback(), content::ISOLATED_WORLD_ID_GLOBAL);
    observer.WaitForGainedEvent();
  }

  void FlushAudioFocusManager() {
    mojo::Remote<media_session::mojom::AudioFocusManager> audio_focus_remote;
    content::GetMediaSessionService().BindAudioFocusManager(
        audio_focus_remote.BindNewPipeAndPassReceiver());
    base::test::TestFuture<void> future;
    audio_focus_remote->FlushForTesting(future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  MediaSessionInfo::SessionState GetMediaSessionState(
      content::MediaSession& media_session) {
    base::test::TestFuture<media_session::mojom::MediaSessionInfoPtr> future;
    media_session.GetMediaSessionInfo(future.GetCallback());
    return future.Get()->state;
  }

  content::MediaSession& StartLiveIdleSession() {
    NavigateAndPlayVideo();
    content::MediaSession* media_session =
        content::MediaSession::GetIfExists(web_contents());
    CHECK(media_session);
    ttc_service().StartSession();
    ttc_service().session_controller()->SetSessionLifecycle(
        SessionLifecycle::kLive);
    FlushAudioFocusManager();
    CHECK_EQ(GetMediaSessionState(*media_session),
             MediaSessionInfo::SessionState::kActive);
    return *media_session;
  }

  content::MediaSession& StartLiveDuckedSession() {
    content::MediaSession& media_session = StartLiveIdleSession();
    ttc_service().session_controller()->OnSpeakerChanged(Speaker::kModel);
    FlushAudioFocusManager();
    CHECK_EQ(GetMediaSessionState(media_session),
             MediaSessionInfo::SessionState::kDucking);
    return media_session;
  }
};

class AudioDuckingControllerBrowserTest
    : public AudioDuckingControllerBrowserTestBase {
 public:
  AudioDuckingControllerBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(kTtcAudioDucking);
  }
  ~AudioDuckingControllerBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class AudioDuckingControllerDisabledBrowserTest
    : public AudioDuckingControllerBrowserTestBase {
 public:
  AudioDuckingControllerDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(kTtcAudioDucking);
  }
  ~AudioDuckingControllerDisabledBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class AudioDuckingControllerZeroDelayBrowserTest
    : public AudioDuckingControllerBrowserTestBase {
 public:
  AudioDuckingControllerZeroDelayBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kTtcAudioDucking, {{"user_speech_unduck_delay", "0s"}});
  }
  ~AudioDuckingControllerZeroDelayBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       DoesNotDuckPlayingTabWhenSessionStartsIdle) {
  NavigateAndPlayVideo();
  content::MediaSession* media_session =
      content::MediaSession::GetIfExists(web_contents());
  ASSERT_TRUE(media_session);
  ASSERT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kActive);

  ttc_service().StartSession();
  ttc_service().session_controller()->SetSessionLifecycle(
      SessionLifecycle::kLive);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       DucksPlayingTabWhenModelSpeaks) {
  content::MediaSession& media_session = StartLiveIdleSession();

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kModel);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       RestoresDuckedTabWhenModelStopsSpeaking) {
  content::MediaSession& media_session = StartLiveDuckedSession();

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       DucksPlayingTabWhenUserSpeaks) {
  content::MediaSession& media_session = StartLiveIdleSession();

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kUser);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       RemainsDuckedImmediatelyAfterUserStopsSpeaking) {
  content::MediaSession& media_session = StartLiveIdleSession();
  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kUser);
  FlushAudioFocusManager();
  ASSERT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       RestoresDuckedTabAfterUserSpeechUnduckDelay) {
  content::MediaSession& media_session = StartLiveIdleSession();
  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kUser);
  FlushAudioFocusManager();
  ASSERT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(1200));
  run_loop.Run();
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(
    AudioDuckingControllerBrowserTest,
    RestoresImmediatelyWhenSessionFinishesDuringGraceWindow) {
  content::MediaSession& media_session = StartLiveIdleSession();
  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kUser);
  FlushAudioFocusManager();
  ASSERT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
  ttc_service().session_controller()->SetSessionLifecycle(
      SessionLifecycle::kFinished);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       RestoresDuckedTabOnSessionEnd) {
  content::MediaSession& media_session = StartLiveDuckedSession();

  ttc_service().EndSession();
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       DucksTabStartedWhileModelIsSpeaking) {
  ttc_service().StartSession();
  ttc_service().session_controller()->SetSessionLifecycle(
      SessionLifecycle::kLive);
  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kModel);
  FlushAudioFocusManager();

  NavigateAndPlayVideo();
  FlushAudioFocusManager();
  content::MediaSession* media_session =
      content::MediaSession::GetIfExists(web_contents());
  ASSERT_TRUE(media_session);

  EXPECT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kDucking);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       RestoresOnSessionLifecycleFinished) {
  content::MediaSession& media_session = StartLiveDuckedSession();

  ttc_service().session_controller()->SetSessionLifecycle(
      SessionLifecycle::kFinished);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       DucksTabWhenModelSpeaksWhileMuted) {
  content::MediaSession& media_session = StartLiveIdleSession();
  ASSERT_TRUE(ttc_service().SetMicMuted(true));
  FlushAudioFocusManager();
  ASSERT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kActive);

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kModel);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerBrowserTest,
                       RestoresAudioWhenLastControllerDestroyed) {
  NavigateAndPlayVideo();
  content::MediaSession* media_session =
      content::MediaSession::GetIfExists(web_contents());
  ASSERT_TRUE(media_session);
  ASSERT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kActive);

  auto controller_1 = std::make_unique<AudioDuckingController>();
  auto controller_2 = std::make_unique<AudioDuckingController>();
  controller_1->OnSpeakerChanged(Speaker::kModel);
  controller_2->OnSpeakerChanged(Speaker::kModel);
  FlushAudioFocusManager();
  ASSERT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kDucking);

  controller_1.reset();
  FlushAudioFocusManager();
  ASSERT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kDucking);

  controller_2.reset();
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerDisabledBrowserTest,
                       DoesNotDuckWhenFeatureDisabled) {
  NavigateAndPlayVideo();
  content::MediaSession* media_session =
      content::MediaSession::GetIfExists(web_contents());
  ASSERT_TRUE(media_session);
  ASSERT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kActive);

  ttc_service().StartSession();
  ttc_service().session_controller()->SetSessionLifecycle(
      SessionLifecycle::kLive);
  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kModel);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(*media_session),
            MediaSessionInfo::SessionState::kActive);
}

IN_PROC_BROWSER_TEST_F(AudioDuckingControllerZeroDelayBrowserTest,
                       RestoresImmediatelyAfterUserStopsSpeakingWhenDelayZero) {
  content::MediaSession& media_session = StartLiveIdleSession();
  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kUser);
  FlushAudioFocusManager();
  ASSERT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kDucking);

  ttc_service().session_controller()->OnSpeakerChanged(Speaker::kIdle);
  FlushAudioFocusManager();

  EXPECT_EQ(GetMediaSessionState(media_session),
            MediaSessionInfo::SessionState::kActive);
}

}  // namespace
}  // namespace ttc
