// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// getDisplayMedia() tests that go through the screen capture picker.
//
// On macOS these tests use the fake native screen capture picker. Their first
// attempt often fails when browser_tests runs them in parallel with other
// tests (crbug.com/590645673), so on macOS this file is built into
// interactive_ui_tests, which runs one test at a time. On other platforms it
// is built into browser_tests.

#include <string>
#include <tuple>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "build/config/chromebox_for_meetings/buildflags.h"  // PLATFORM_CFM
#include "chrome/browser/media/webrtc/webrtc_browsertest_base.h"
#include "chrome/browser/media/webrtc/webrtc_getdisplaymedia_browsertest_base.h"
#include "chrome/common/chrome_switches.h"
#include "content/public/browser/audio_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "media/audio/audio_system.h"
#include "media/base/media_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/policy/dlp/dlp_content_restriction_set.h"
#include "chrome/browser/ash/policy/dlp/test/dlp_content_manager_test_helper.h"
#endif

namespace {

using ::testing::Bool;
using ::testing::Combine;

struct TestConfigForPicker {
  TestConfigForPicker(bool should_prefer_current_tab,
                      bool accept_this_tab_capture)
      : should_prefer_current_tab(should_prefer_current_tab),
        accept_this_tab_capture(accept_this_tab_capture) {}

  explicit TestConfigForPicker(std::tuple<bool, bool> input_tuple)
      : TestConfigForPicker(std::get<0>(input_tuple),
                            std::get<1>(input_tuple)) {}

  // If true, specify {preferCurrentTab: true}.
  // Otherwise, either don't specify it, or set it to false.
  bool should_prefer_current_tab;

  // |accept_this_tab_capture| is only applicable if
  // |should_prefer_current_tab| is set to true. Then, setting
  // |accept_this_tab_capture| to true accepts the current tab, and
  // |accept_this_tab_capture| set to false implies dismissing the media picker.
  bool accept_this_tab_capture;
};

struct TestConfigForRestrictOwnAudio {
  TestConfigForRestrictOwnAudio(bool restrict_own_audio,
                                bool suppress_local_audio_playback)
      : restrict_own_audio(restrict_own_audio),
        suppress_local_audio_playback(suppress_local_audio_playback) {}

  explicit TestConfigForRestrictOwnAudio(std::tuple<bool, bool> input_tuple)
      : TestConfigForRestrictOwnAudio(std::get<0>(input_tuple),
                                      std::get<1>(input_tuple)) {}
  bool restrict_own_audio;
  bool suppress_local_audio_playback;
};

}  // namespace

// Top level test for getDisplayMedia().
// Pops picker UI and shares by default.
class WebRtcScreenCaptureBrowserTestWithPicker
    : public WebRtcScreenCaptureBrowserTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  WebRtcScreenCaptureBrowserTestWithPicker() : test_config_(GetParam()) {
#if BUILDFLAG(IS_MAC)
    feature_list_.InitAndEnableFeature(media::kUseSCContentSharingPicker);
#endif
  }

  void SetUp() override {
    if (!test_config_.should_prefer_current_tab &&
        !test_config_.accept_this_tab_capture) {
      GTEST_SKIP();
    }
#if BUILDFLAG(PLATFORM_CFM)
    if (test_config_.should_prefer_current_tab &&
        !test_config_.accept_this_tab_capture) {
      GTEST_SKIP() << "Skipping test: CFMs always automatically accept "
                      "current-tab captures.";
    }
#endif
#if BUILDFLAG(IS_WIN)
    if (!test_config_.should_prefer_current_tab) {
      // Win bots don't usually have GPU adapter, therefore DXGI capturers
      // aren't available. WGC capturers aren't available on older platforms.
      // Therefore we can't capture screens.
      GTEST_SKIP() << "Skipping desktop capture tests";
    }
#elif BUILDFLAG(IS_MAC)
    if (!test_config_.should_prefer_current_tab &&
        base::mac::MacOSVersion() < 26'04'00) {
      // Automated desktop capture without system-level TCC permissions uses
      // the fake native picker, which is only enabled on macOS 26.4+.
      GTEST_SKIP() << "Skipping desktop capture tests on macOS < 26.4";
    }
#endif
    WebRtcScreenCaptureBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
    if (test_config_.should_prefer_current_tab) {
      command_line->AppendSwitch(test_config_.accept_this_tab_capture
                                     ? switches::kThisTabCaptureAutoAccept
                                     : switches::kThisTabCaptureAutoReject);
    } else {
      command_line->AppendSwitch(switches::kAutoSelectScreenCaptureSource);
#if BUILDFLAG(IS_MAC)
      command_line->AppendSwitch(switches::kUseFakeNativeScreenCapturePicker);
#endif
    }
  }

  bool PreferCurrentTab() const override {
    return test_config_.should_prefer_current_tab;
  }

  const TestConfigForPicker test_config_;

#if BUILDFLAG(IS_MAC)
 private:
  base::test::ScopedFeatureList feature_list_;
#endif
};

INSTANTIATE_TEST_SUITE_P(
    All,
    WebRtcScreenCaptureBrowserTestWithPicker,
    Combine(
        /*should_prefer_current_tab=*/Bool(),
        /*accept_this_tab_capture=*/Bool()),
    [](const testing::TestParamInfo<
        WebRtcScreenCaptureBrowserTestWithPicker::ParamType>& info) {
      return base::JoinString(
          {std::get<0>(info.param) ? "PreferCurrentTab" : "Standard",
           std::get<1>(info.param) ? "Accept" : "Reject"},
          "_");
    });

// TODO(crbug.com/40744542): Real desktop capture is flaky on below platforms.
// TODO(crbug.com/41493366): enable this flaky test.
// TODO(crbug.com/461258716): enable this flaky test.
// TODO(crbug.com/590645673): Re-enable on Mac in a follow-up.
#if (BUILDFLAG(IS_LINUX) && defined(MEMORY_SANITIZER)) || BUILDFLAG(IS_MAC)
#define MAYBE_ScreenCaptureVideo DISABLED_ScreenCaptureVideo
#else
#define MAYBE_ScreenCaptureVideo ScreenCaptureVideo
#endif
IN_PROC_BROWSER_TEST_P(WebRtcScreenCaptureBrowserTestWithPicker,
                       MAYBE_ScreenCaptureVideo) {
  ASSERT_TRUE(embedded_test_server()->Start());

  content::WebContents* tab = OpenTestPageInNewTab(kMainHtmlPage);
  RunGetDisplayMedia(tab,
                     GetConstraints(
                         /*video=*/true, /*audio=*/false),
                     /*expect_success=*/test_config_.accept_this_tab_capture);
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(WebRtcScreenCaptureBrowserTestWithPicker,
                       ScreenCaptureVideoWithDlp) {
  ASSERT_TRUE(embedded_test_server()->Start());

  policy::DlpContentManagerTestHelper helper;
  content::WebContents* tab = OpenTestPageInNewTab(kMainHtmlPage);
  RunGetDisplayMedia(tab,
                     GetConstraints(
                         /*video=*/true, /*audio=*/false),
                     /*expect_success=*/test_config_.accept_this_tab_capture);

  if (!test_config_.accept_this_tab_capture) {
    // This test is not relevant for this parameterized test case because it
    // does not capture the tab/display surface.
    return;
  }

  EXPECT_EQ(content::EvalJs(tab->GetPrimaryMainFrame(), "waitVideoUnmuted();"),
            "unmuted");

  const policy::DlpContentRestrictionSet kScreenShareRestricted(
      policy::DlpContentRestriction::kScreenShare,
      policy::DlpRulesManager::Level::kBlock);

  helper.ChangeConfidentiality(tab, kScreenShareRestricted);
  content::WaitForLoadStop(tab);

  EXPECT_EQ(content::EvalJs(tab->GetPrimaryMainFrame(), "waitVideoMuted();"),
            "muted");

  const policy::DlpContentRestrictionSet kEmptyRestrictionSet;
  helper.ChangeConfidentiality(tab, kEmptyRestrictionSet);

  EXPECT_EQ(content::EvalJs(tab->GetPrimaryMainFrame(), "waitVideoUnmuted();"),
            "unmuted");
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// TODO(crbug.com/40744542): Real desktop capture is flaky on below platforms.
// TODO(crbug.com/41493366): enable this flaky test.
// TODO(crbug.com/461258716): enable this flaky test.
// On linux debug bots, it's flaky as well.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_ScreenCaptureVideoAndAudio DISABLED_ScreenCaptureVideoAndAudio
// On linux asan and msan bots, it's flaky as well.
#elif BUILDFLAG(IS_LINUX) && \
    (defined(ADDRESS_SANITIZER) || defined(MEMORY_SANITIZER))
#define MAYBE_ScreenCaptureVideoAndAudio DISABLED_ScreenCaptureVideoAndAudio
#else
#define MAYBE_ScreenCaptureVideoAndAudio ScreenCaptureVideoAndAudio
#endif
IN_PROC_BROWSER_TEST_P(WebRtcScreenCaptureBrowserTestWithPicker,
                       MAYBE_ScreenCaptureVideoAndAudio) {
  ASSERT_TRUE(embedded_test_server()->Start());

  content::WebContents* tab = OpenTestPageInNewTab(kMainHtmlPage);
  RunGetDisplayMedia(tab,
                     GetConstraints(
                         /*video=*/true, /*audio=*/true),
                     /*expect_success=*/test_config_.accept_this_tab_capture);
}

// RestrictOwnAudio is only supported on macOS and Windows.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
class GetDisplayMediaRestrictOwnAudioTest
    : public WebRtcTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  GetDisplayMediaRestrictOwnAudioTest() : test_config_(GetParam()) {}

  void SetUp() override {
#if BUILDFLAG(IS_MAC)
    // Automated screen capture without system-level TCC permissions uses the
    // fake native picker, which is only enabled from macOS 26.4.
    if (base::mac::MacOSVersion() < 26'04'00) {
      GTEST_SKIP() << "Skipping test on macOS < 26.4...";
    }
#endif
    WebRtcTestBase::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kAutoSelectScreenCaptureSource);
    command_line->AppendSwitch(switches::kSystemAudioCaptureDefaultChecked);
#if BUILDFLAG(IS_MAC)
    command_line->AppendSwitch(switches::kUseFakeNativeScreenCapturePicker);
#endif
  }

  void SetUpOnMainThread() override {
    WebRtcTestBase::SetUpOnMainThread();
    // Ensure that the bot has audio devices since we know that the test will
    // fail without it. getDisplayMedia() hangs on bots without audio devices
    // unless fake audio is used. A real audio track is required to verify that
    // both the device ID and track label are correct; hence using a fake audio
    // device will not work for this test.
    if (!HasAudioOutputDevices() || !HasAudioInputDevices()) {
      GTEST_SKIP() << "Missing audio devices: skipping test...";
    }
  }

  void SetUpInProcessBrowserTestFixture() override {
#if BUILDFLAG(IS_MAC)
    feature_list_.InitWithFeatures(
        {blink::features::kRestrictOwnAudio, media::kUseSCContentSharingPicker},
        {});
#elif BUILDFLAG(IS_WIN)
    feature_list_.InitWithFeatures({blink::features::kRestrictOwnAudio}, {});
#endif

    WebRtcTestBase::SetUpInProcessBrowserTestFixture();

    DetectErrorsInJavaScript();
  }

  // Synchronously checks if the system/bot has audio output devices.
  bool HasAudioOutputDevices() {
    bool has_devices = false;
    base::RunLoop run_loop;
    auto audio_system = content::CreateAudioSystemForAudioService();
    audio_system->HasOutputDevices(base::BindOnce(
        [](base::OnceClosure finished_callback, bool* result, bool received) {
          *result = received;
          std::move(finished_callback).Run();
        },
        run_loop.QuitClosure(), &has_devices));
    run_loop.Run();
    return has_devices;
  }
  // Synchronously checks if the system/bot has audio input devices.
  bool HasAudioInputDevices() {
    bool has_devices = false;
    base::RunLoop run_loop;
    auto audio_system = content::CreateAudioSystemForAudioService();
    audio_system->HasInputDevices(base::BindOnce(
        [](base::OnceClosure finished_callback, bool* result, bool received) {
          *result = received;
          std::move(finished_callback).Run();
        },
        run_loop.QuitClosure(), &has_devices));
    run_loop.Run();
    return has_devices;
  }

  std::string GetConstraintsSystemAudio(bool suppress_local_audio_playback,
                                        bool restrict_own_audio) const {
    return base::StringPrintf(
        "{video: true, audio: {suppressLocalAudioPlayback: %s, "
        "restrictOwnAudio: %s}, preferCurrentTab: false, systemAudio: "
        "\"include\"}",
        base::ToString(suppress_local_audio_playback),
        base::ToString(restrict_own_audio));
  }

  const TestConfigForRestrictOwnAudio test_config_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    GetDisplayMediaRestrictOwnAudioTest,
    Combine(
        /*restrict_own_audio=*/Bool(),
        /*suppress_local_audio_playback=*/Bool()),
    [](const testing::TestParamInfo<
        GetDisplayMediaRestrictOwnAudioTest::ParamType>& info) {
      return base::JoinString(
          {
              std::get<0>(info.param) ? "RestrictOwnAudio"
                                      : "NoRestrictOwnAudio",
              std::get<1>(info.param) ? "SuppressLocalAudio"
                                      : "NoSuppressLocalAudio",
          },
          "_");
    });

IN_PROC_BROWSER_TEST_P(GetDisplayMediaRestrictOwnAudioTest,
                       ScreenCaptureWithRestrictOwnAudio) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* tab = OpenTestPageInNewTab(kMainHtmlPage);
  RunGetDisplayMedia(
      tab,
      GetConstraintsSystemAudio(test_config_.suppress_local_audio_playback,
                                test_config_.restrict_own_audio),
      /*expect_success=*/true);
  EXPECT_EQ(content::EvalJs(tab->GetPrimaryMainFrame(), "hasAudioTrack();"),
            "true");
  EXPECT_EQ(
      content::EvalJs(tab->GetPrimaryMainFrame(), "getAudioTrackLabel();"),
      "System Audio");

  if (test_config_.restrict_own_audio) {
    EXPECT_EQ(
        content::EvalJs(tab->GetPrimaryMainFrame(), "getAudioDeviceId();"),
        "loopbackWithoutChrome");
  } else if (test_config_.suppress_local_audio_playback) {
    EXPECT_EQ(
        content::EvalJs(tab->GetPrimaryMainFrame(), "getAudioDeviceId();"),
        "loopbackWithMute");
  } else {
    EXPECT_EQ(
        content::EvalJs(tab->GetPrimaryMainFrame(), "getAudioDeviceId();"),
        "loopback");
  }
}

#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
