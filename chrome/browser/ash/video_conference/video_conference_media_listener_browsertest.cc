// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/video_conference/video_conference_media_listener.h"

#include <algorithm>
#include <memory>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_switches.h"
#include "ash/system/video_conference/fake_video_conference_tray_controller.h"
#include "ash/system/video_conference/video_conference_tray_controller.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "chrome/browser/ash/video_conference/video_conference_manager_ash.h"
#include "chrome/browser/ash/video_conference/video_conference_manager_client_common.h"
#include "chrome/browser/ash/video_conference/video_conference_web_app.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/page_type.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace ash {

class FakeVideoConferenceMediaListener : public VideoConferenceMediaListener {
 public:
  struct State {
    int video_capture_count = 0;
    int audio_capture_count = 0;
    int window_capture_count = 0;
    int display_capture_count = 0;
  };

  FakeVideoConferenceMediaListener()
      : VideoConferenceMediaListener(
            base::DoNothing(),
            base::BindRepeating(
                [](content::WebContents* contents) -> VideoConferenceWebApp* {
                  // Should not be called.
                  EXPECT_TRUE(false);
                  return nullptr;
                }),
            base::DoNothing()) {}

  FakeVideoConferenceMediaListener(const FakeVideoConferenceMediaListener&) =
      delete;
  FakeVideoConferenceMediaListener& operator=(
      const FakeVideoConferenceMediaListener&) = delete;

  ~FakeVideoConferenceMediaListener() override = default;

  // webrtc::MediaCaptureIndicator::Observer overrides
  void OnIsCapturingVideoChanged(content::WebContents* contents,
                                 bool is_capturing_video) override {
    state_.video_capture_count += is_capturing_video ? 1 : -1;
  }

  void OnIsCapturingAudioChanged(content::WebContents* contents,
                                 bool is_capturing_audio) override {
    state_.audio_capture_count += is_capturing_audio ? 1 : -1;
  }

  void OnIsCapturingWindowChanged(content::WebContents* contents,
                                  bool is_capturing_window) override {
    state_.window_capture_count += is_capturing_window ? 1 : -1;
  }

  void OnIsCapturingDisplayChanged(content::WebContents* contents,
                                   bool is_capturing_display) override {
    state_.display_capture_count += is_capturing_display ? 1 : -1;
  }

  State& state() { return state_; }

 private:
  State state_;
};

class VideoConferenceMediaListenerBrowserTest : public InProcessBrowserTest {
 public:
  VideoConferenceMediaListenerBrowserTest() = default;

  VideoConferenceMediaListenerBrowserTest(
      const VideoConferenceMediaListenerBrowserTest&) = delete;
  VideoConferenceMediaListenerBrowserTest& operator=(
      const VideoConferenceMediaListenerBrowserTest&) = delete;

  ~VideoConferenceMediaListenerBrowserTest() override = default;

  void SetUp() override {
    InitFeatures();
    InProcessBrowserTest::SetUp();
  }

 protected:
  virtual void InitFeatures() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kFeatureManagementVideoConference);
  }

  base::test::ScopedFeatureList scoped_feature_list_;

 public:
  // Adds a fake media device with the specified `MediaStreamType` and starts
  // the capturing.
  // Returns a callback to stop the capturing.
  base::OnceCallback<void()> StartCapture(
      content::WebContents* web_contents,
      blink::mojom::MediaStreamType stream_type) {
    auto devices = CreateFakeDevice(stream_type);

    auto ui = GetCaptureIndicator()->RegisterMediaStream(web_contents, devices);

    ui->OnStarted(base::RepeatingClosure(),
                  content::MediaStreamUI::SourceCallback(),
                  /*label=*/std::string(), /*screen_capture_ids=*/{},
                  content::MediaStreamUI::StateChangeCallback());

    return base::BindOnce(
        [](std::unique_ptr<content::MediaStreamUI> ui) { ui.reset(); },
        std::move(ui));
  }

  VideoConferenceWebApp* CreateVcWebAppInNewTab() {
    EXPECT_TRUE(AddTabAtIndex(tab_count_, GURL("about:blank"),
                              ui::PAGE_TRANSITION_LINK));

    auto* web_contents =
        browser()->tab_strip_model()->GetWebContentsAt(tab_count_);
    tab_count_++;
    return CreateVcWebApp(web_contents);
  }

 private:
  scoped_refptr<MediaStreamCaptureIndicator> GetCaptureIndicator() {
    return MediaCaptureDevicesDispatcher::GetInstance()
        ->GetMediaStreamCaptureIndicator();
  }

  VideoConferenceWebApp* CreateVcWebApp(content::WebContents* web_contents) {
    content::WebContentsUserData<VideoConferenceWebApp>::CreateForWebContents(
        web_contents, base::UnguessableToken::Create(),
        base::BindRepeating([](const base::UnguessableToken& id) {}),
        base::DoNothingAs<void(VideoConferenceClientUpdate)>());

    return content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
        web_contents);
  }

  blink::mojom::StreamDevices CreateFakeDevice(
      blink::mojom::MediaStreamType stream_type) {
    blink::mojom::StreamDevices fake_devices;
    blink::MediaStreamDevice device(stream_type, "fake_device", "fake_device");

    if (stream_type ==
            blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE ||
        stream_type ==
            blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE) {
      device.display_media_info = media::mojom::DisplayMediaInformation::New(
          media::mojom::DisplayCaptureSurfaceType::WINDOW,
          /*logical_surface=*/true, media::mojom::CursorCaptureType::NEVER,
          /*capture_handle=*/nullptr,
          /*initial_zoom_level=*/100);
    }

    if (blink::IsAudioInputMediaType(stream_type)) {
      fake_devices.audio_device = device;
    } else if (blink::IsVideoInputMediaType(stream_type)) {
      fake_devices.video_device = device;
    } else {
      NOTREACHED();
    }

    return fake_devices;
  }

  int tab_count_{0};
};

// Tests video capturing is correctly detected by VideoConferenceMediaListener.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       DeviceVideoCapturing) {
  std::unique_ptr<FakeVideoConferenceMediaListener> media_listener =
      std::make_unique<FakeVideoConferenceMediaListener>();

  // Start video capture
  auto* vc_app1 = CreateVcWebAppInNewTab();
  auto stop_capture_callback1 =
      StartCapture(&vc_app1->GetWebContents(),
                   blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  EXPECT_EQ(media_listener->state().video_capture_count, 1);

  auto* vc_app2 = CreateVcWebAppInNewTab();
  auto stop_capture_callback2 =
      StartCapture(&vc_app2->GetWebContents(),
                   blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  EXPECT_EQ(media_listener->state().video_capture_count, 2);

  // Stop video capture
  std::move(stop_capture_callback1).Run();
  EXPECT_EQ(media_listener->state().video_capture_count, 1);

  std::move(stop_capture_callback2).Run();
  EXPECT_EQ(media_listener->state().video_capture_count, 0);
}

// Tests audio capturing is correctly detected by VideoConferenceMediaListener.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       DeviceAudioCapturing) {
  std::unique_ptr<FakeVideoConferenceMediaListener> media_listener =
      std::make_unique<FakeVideoConferenceMediaListener>();

  // Start audio capture
  auto* vc_app1 = CreateVcWebAppInNewTab();
  auto stop_capture_callback1 =
      StartCapture(&vc_app1->GetWebContents(),
                   blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
  EXPECT_EQ(media_listener->state().audio_capture_count, 1);

  auto* vc_app2 = CreateVcWebAppInNewTab();
  auto stop_capture_callback2 =
      StartCapture(&vc_app2->GetWebContents(),
                   blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
  EXPECT_EQ(media_listener->state().audio_capture_count, 2);

  // Stop audio capture
  std::move(stop_capture_callback1).Run();
  EXPECT_EQ(media_listener->state().audio_capture_count, 1);

  std::move(stop_capture_callback2).Run();
  EXPECT_EQ(media_listener->state().audio_capture_count, 0);
}

// Tests desktop capturing is correctly detected by
// VideoConferenceMediaListener.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       DesktopCapturing) {
  std::unique_ptr<FakeVideoConferenceMediaListener> media_listener =
      std::make_unique<FakeVideoConferenceMediaListener>();

  // Start desktop capture
  auto* vc_app1 = CreateVcWebAppInNewTab();
  auto stop_capture_callback1 =
      StartCapture(&vc_app1->GetWebContents(),
                   blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE);
  EXPECT_EQ(media_listener->state().window_capture_count, 1);

  auto* vc_app2 = CreateVcWebAppInNewTab();
  auto stop_capture_callback2 =
      StartCapture(&vc_app2->GetWebContents(),
                   blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE);
  EXPECT_EQ(media_listener->state().window_capture_count, 2);

  // Stop desktop capture
  std::move(stop_capture_callback1).Run();
  EXPECT_EQ(media_listener->state().window_capture_count, 1);

  std::move(stop_capture_callback2).Run();
  EXPECT_EQ(media_listener->state().window_capture_count, 0);
}

IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       TestExtensionIDShouldNotBeTracked) {
  std::unique_ptr<FakeVideoConferenceMediaListener> media_listener =
      std::make_unique<FakeVideoConferenceMediaListener>();

  // We can't directly navigate to TestExtensionUrl, so we use this workaround
  // to set the url afterwards.
  EXPECT_TRUE(AddTabAtIndex(0, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  for (const std::string& app_id : kIdsToSkipForVideoConference) {
    const GURL url = GURL(base::StrCat(
        {"chrome-extension://", app_id, "/_generated_background_page.html"}));
    web_contents->GetController().GetLastCommittedEntry()->SetURL(GURL(url));

    // Verify that the url is indeed changed.
    EXPECT_EQ(web_contents->GetURL().GetHost(), app_id);

    // Access video.
    auto stop_capture_callback = StartCapture(
        web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);

    // Verify no app is tracked.
    EXPECT_EQ(media_listener->state().window_capture_count, 0);

    // Verify that VideoConferenceWebApp is not created for web_contents.
    EXPECT_EQ(
        content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
            web_contents),
        nullptr);
  }
}

// Tests request-on-mute functionality appropriately updates tray controller.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest, RequestOnMute) {
  FakeVideoConferenceTrayController* controller =
      static_cast<FakeVideoConferenceTrayController*>(
          VideoConferenceTrayController::Get());
  ASSERT_TRUE(controller);

  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  auto* vc_app1 = CreateVcWebAppInNewTab();
  auto* vc_app2 = CreateVcWebAppInNewTab();

  vc_manager->SetSystemMediaDeviceStatus(VideoConferenceMediaDevice::kCamera,
                                         /*enabled=*/false);

  // Initially should be zero.
  EXPECT_EQ(controller->device_used_while_disabled_records().size(), 0u);

  // Start capture (and store callback in variable to prevent destructor from
  // stopping capture).
  auto stop_capture_callback1 =
      StartCapture(&vc_app1->GetWebContents(),
                   blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  EXPECT_EQ(controller->device_used_while_disabled_records().size(), 1u);

  vc_manager->SetSystemMediaDeviceStatus(
      VideoConferenceMediaDevice::kMicrophone,
      /*enabled=*/false);
  auto stop_capture_callback2 =
      StartCapture(&vc_app2->GetWebContents(),
                   blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
  EXPECT_EQ(controller->device_used_while_disabled_records().size(), 2u);
}

// Tests that a VC webapp corresponding to an extension is removed from the
// client when capturing stops.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       ExtensionRemovedWhenCapturingStopped) {
  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  std::unique_ptr<FakeVideoConferenceMediaListener> media_listener =
      std::make_unique<FakeVideoConferenceMediaListener>();

  EXPECT_TRUE(AddTabAtIndex(0, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  // Start capturing camera (this should create a VCWebApp on the VC client).
  auto stop_capture_callback = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);

  // Get that VCWebApp.
  auto* vc_app =
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents);
  ASSERT_TRUE(vc_app);

  // Make `vc_app` an extension.
  vc_app->state().is_extension = true;

  vc_manager->GetMediaApps(base::BindLambdaForTesting([](MediaApps apps) {
    EXPECT_EQ(apps.size(), 1u);
    EXPECT_TRUE(apps[0].is_capturing_camera);
    EXPECT_FALSE(apps[0].is_capturing_microphone);
    EXPECT_FALSE(apps[0].is_capturing_screen);
  }));

  std::move(stop_capture_callback).Run();

  // The VC app for the extension should be destroyed and removed from client.
  vc_manager->GetMediaApps(base::BindLambdaForTesting(
      [](MediaApps apps) { EXPECT_EQ(apps.size(), 0u); }));

  // The VCWebApp associated with this webcontents should have been destroyed.
  EXPECT_FALSE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));
}

// Verifies that navigating while capture is active keeps the VC app registered
// if an overlapping same-kind stream starts before the old stream ends, and
// removes it once all capture stops.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       PrimaryPageChangeWhileCapturingOverlappingStream) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title1.html"),
                            ui::PAGE_TRANSITION_LINK));
  browser()->tab_strip_model()->ActivateTabAt(0);
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  auto stop_stream1 = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  ASSERT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  // Navigate while stream 1 is active, then start overlapping stream 2 before
  // stream 1 tears down (1 -> 2 -> 1 transition).
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  ASSERT_EQ(web_contents->GetLastCommittedURL(), url2);
  ASSERT_EQ(
      web_contents->GetController().GetLastCommittedEntry()->GetPageType(),
      content::PAGE_TYPE_NORMAL);
  EXPECT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  auto stop_stream2 = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  std::move(stop_stream1).Run();

  // Stream 2 is still capturing, so the app must remain tracked.
  EXPECT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));
  vc_manager->GetMediaApps(base::BindLambdaForTesting([](MediaApps apps) {
    ASSERT_EQ(apps.size(), 1u);
    EXPECT_TRUE(apps[0].is_capturing_camera);
  }));

  // Once stream 2 stops, the deferred removal completes.
  std::move(stop_stream2).Run();
  EXPECT_FALSE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));
  vc_manager->GetMediaApps(base::BindLambdaForTesting(
      [](MediaApps apps) { EXPECT_EQ(apps.size(), 0u); }));
}

// Verifies that navigating while capturing microphone or screen defers removal
// until capture stops and removes the app immediately when it ends.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       PrimaryPageChangeWhileCapturingAudioAndScreen) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(AddTabAtIndex(0, url1, ui::PAGE_TRANSITION_LINK));
  browser()->tab_strip_model()->ActivateTabAt(0);
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  for (blink::mojom::MediaStreamType stream_type :
       {blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
        blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE}) {
    SCOPED_TRACE(static_cast<int>(stream_type));
    auto stop_stream = StartCapture(web_contents, stream_type);
    ASSERT_TRUE(
        content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
            web_contents));

    const GURL next_url =
        web_contents->GetLastCommittedURL() == url1 ? url2 : url1;
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), next_url));
    ASSERT_EQ(web_contents->GetLastCommittedURL(), next_url);
    ASSERT_EQ(
        web_contents->GetController().GetLastCommittedEntry()->GetPageType(),
        content::PAGE_TYPE_NORMAL);
    EXPECT_TRUE(
        content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
            web_contents));

    std::move(stop_stream).Run();
    EXPECT_FALSE(
        content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
            web_contents));
    vc_manager->GetMediaApps(base::BindLambdaForTesting(
        [](MediaApps apps) { EXPECT_EQ(apps.size(), 0u); }));
  }
}

// Verifies that a different media kind starting while removal is deferred does
// not cancel deferred removal, so the entry is removed once all capture ends
// and a subsequent capture creates a fresh `VideoConferenceWebApp`.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       PrimaryPageChangeWhileCapturingDifferentMediaKind) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title1.html"),
                            ui::PAGE_TRANSITION_LINK));
  browser()->tab_strip_model()->ActivateTabAt(0);
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  auto stop_camera = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  auto* initial_app =
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents);
  ASSERT_TRUE(initial_app);
  const base::UnguessableToken initial_id = initial_app->state().id;

  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  ASSERT_EQ(web_contents->GetLastCommittedURL(), url2);
  ASSERT_EQ(
      web_contents->GetController().GetLastCommittedEntry()->GetPageType(),
      content::PAGE_TYPE_NORMAL);

  auto stop_mic = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
  std::move(stop_camera).Run();
  EXPECT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  std::move(stop_mic).Run();
  EXPECT_FALSE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  // Starting a new capture on the navigated page creates a fresh entry.
  auto stop_new_mic = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
  auto* new_app =
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents);
  ASSERT_TRUE(new_app);
  EXPECT_NE(new_app->state().id, initial_id);
  EXPECT_FALSE(new_app->remove_on_capture_end());
  std::move(stop_new_mic).Run();
}

// Verifies that a second primary-page change while removal is already deferred
// keeps tracking active capture until it ends.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       PrimaryPageChangeWhileCapturingMultipleNavigations) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(AddTabAtIndex(0, url1, ui::PAGE_TRANSITION_LINK));
  browser()->tab_strip_model()->ActivateTabAt(0);
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  auto stop_camera = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  ASSERT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  ASSERT_EQ(web_contents->GetLastCommittedURL(), url2);
  EXPECT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_EQ(web_contents->GetLastCommittedURL(), url1);
  EXPECT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  std::move(stop_camera).Run();
  EXPECT_FALSE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));
  vc_manager->GetMediaApps(base::BindLambdaForTesting(
      [](MediaApps apps) { EXPECT_EQ(apps.size(), 0u); }));
}

// Verifies that closing a tab while removal is deferred removes the VC app
// cleanly.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerBrowserTest,
                       PrimaryPageChangeWhileCapturingTabClosed) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title1.html"),
                            ui::PAGE_TRANSITION_LINK));
  browser()->tab_strip_model()->ActivateTabAt(0);
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  auto stop_camera = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  ASSERT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title2.html")));
  ASSERT_TRUE(
      content::WebContentsUserData<VideoConferenceWebApp>::FromWebContents(
          web_contents));

  content::WebContentsDestroyedWatcher destroyed_watcher(web_contents);
  web_contents->Close();
  destroyed_watcher.Wait();
  vc_manager->GetMediaApps(base::BindLambdaForTesting(
      [](MediaApps apps) { EXPECT_EQ(apps.size(), 0u); }));

  std::move(stop_camera).Run();
}

class VideoConferenceMediaListenerGlicDisabledBrowserTest
    : public VideoConferenceMediaListenerBrowserTest {
 protected:
  void InitFeatures() override {
    scoped_feature_list_.InitFromCommandLine(
        /*enable_features=*/"FeatureManagementVideoConference",
        /*disable_features=*/"Glic");
  }
};

// Verifies that navigating a camera-capturing tab to `chrome://glic` does not
// misclassify the deferred old-page capture as Glic.
IN_PROC_BROWSER_TEST_F(VideoConferenceMediaListenerGlicDisabledBrowserTest,
                       PrimaryPageChangeToGlicWhileCapturingCamera) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto* vc_manager = VideoConferenceManagerAsh::Get();
  ASSERT_TRUE(vc_manager);

  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title1.html"),
                            ui::PAGE_TRANSITION_LINK));
  browser()->tab_strip_model()->ActivateTabAt(0);
  auto* web_contents = browser()->tab_strip_model()->GetWebContentsAt(0);

  auto stop_camera = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
  auto stop_mic = StartCapture(
      web_contents, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(chrome::kChromeUIGlicURL)));
  ASSERT_EQ(web_contents->GetLastCommittedURL(),
            GURL(chrome::kChromeUIGlicURL));

  // Stopping mic triggers `HandleMediaUsageUpdate()` while camera capture from
  // the previous page is still active on a `chrome://glic` URL.
  std::move(stop_mic).Run();
  vc_manager->GetMediaApps(base::BindLambdaForTesting([](MediaApps apps) {
    ASSERT_EQ(apps.size(), 1u);
    EXPECT_TRUE(apps[0].is_capturing_camera);
  }));

  std::move(stop_camera).Run();
  vc_manager->GetMediaApps(base::BindLambdaForTesting(
      [](MediaApps apps) { EXPECT_EQ(apps.size(), 0u); }));
}

}  // namespace ash
