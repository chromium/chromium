// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/tab_web_contents_destroyer.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/javascript_dialogs/javascript_tab_modal_dialog_manager_delegate_android.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/tabs/public/async_web_contents_destroyer_data.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/window_container_type.mojom.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace tabs {

namespace {

class NavigationObserver : public content::WebContentsObserver {
 public:
  explicit NavigationObserver(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}

  void DidStartNavigation(content::NavigationHandle* handle) override {
    called_ = true;
  }

  bool called() const { return called_; }

 private:
  bool called_ = false;
};

}  // namespace

class TabWebContentsDestroyerTest : public ChromeRenderViewHostTestHarness {
 public:
  TabWebContentsDestroyerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~TabWebContentsDestroyerTest() override = default;

  TabWebContentsDestroyerTest(const TabWebContentsDestroyerTest&) = delete;
  TabWebContentsDestroyerTest& operator=(const TabWebContentsDestroyerTest&) =
      delete;
};

TEST_F(TabWebContentsDestroyerTest, NullWebContentsHandling) {
  // Passing null should be a safe no-op and not crash or allocate.
  TabWebContentsDestroyer::DestroyWebContents(nullptr);
}

TEST_F(TabWebContentsDestroyerTest, UnresponsiveRendererClosePageTimeout) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));
  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(AsyncWebContentsDestroyerData::WillBeDestroyed(raw_web_contents));

  // 250ms is within the 500ms RenderFrameHostImpl unload timeout.
  task_environment()->FastForwardBy(base::Milliseconds(250));
  EXPECT_FALSE(watcher.IsDestroyed());

  // Fast forward past the 500ms timeout (total 600ms). The 500ms timer fires
  // CloseContents(), which posts Destroy().
  task_environment()->FastForwardBy(base::Milliseconds(350));
  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(TabWebContentsDestroyerTest, FallbackTimerExpiration) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));
  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(AsyncWebContentsDestroyerData::WillBeDestroyed(raw_web_contents));

  // Disconnect the delegate so TabWebContentsDestroyer does not receive
  // CloseContents() from RenderFrameHostImpl's 500ms timeout. This isolates
  // and validates TabWebContentsDestroyer's 2-second fallback safety net.
  raw_web_contents->SetDelegate(nullptr);

  // Fast forward by 1 second (past the 500ms RFH timeout). The 2-second
  // TabWebContentsDestroyer fallback timer has not fired yet.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(watcher.IsDestroyed());

  // Fast forward by another second (total 2 seconds). The fallback timer fires.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(TabWebContentsDestroyerTest, CloseContentsTriggersDeferredDestruction) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));
  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(AsyncWebContentsDestroyerData::WillBeDestroyed(raw_web_contents));

  // Renderer responds to ClosePage or triggers window closure via
  // CloseContents.
  raw_web_contents->GetDelegate()->CloseContents(raw_web_contents);
  EXPECT_FALSE(watcher.IsDestroyed());

  // Running posted tasks triggers destruction without waiting for the 2-second
  // timer.
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(watcher.IsDestroyed());
}

// A closed tab must not receive input while it is shutting down. Input is
// suppressed for the whole graceful-shutdown period, and suppression is
// released before the WebContents is destroyed.
TEST_F(TabWebContentsDestroyerTest, InputIgnoredDuringGracefulShutdown) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);
  ASSERT_FALSE(raw_web_contents->ShouldIgnoreInputEventsForTesting());

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));
  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(raw_web_contents->ShouldIgnoreInputEventsForTesting());

  // Still suppressed partway through the shutdown period.
  task_environment()->FastForwardBy(base::Milliseconds(250));
  ASSERT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(raw_web_contents->ShouldIgnoreInputEventsForTesting());

  // Destruction completes cleanly with suppression held until the end.
  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(TabWebContentsDestroyerTest, RenderProcessCrash) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));
  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(AsyncWebContentsDestroyerData::WillBeDestroyed(raw_web_contents));

  // Simulating render process crash should immediately trigger
  // PrimaryMainFrameRenderProcessGone.
  auto* rph = static_cast<content::MockRenderProcessHost*>(
      raw_web_contents->GetPrimaryMainFrame()->GetProcess());
  rph->SimulateCrash();

  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(TabWebContentsDestroyerTest, ProfileDestruction) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(otr_profile));
  content::WebContents* raw_web_contents = web_contents.get();
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));
  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(AsyncWebContentsDestroyerData::WillBeDestroyed(raw_web_contents));

  // Destroying the observed profile should immediately destroy the WebContents.
  profile()->DestroyOffTheRecordProfile(otr_profile);
  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(TabWebContentsDestroyerTest, DialogSuppressionAndManager) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();

  javascript_dialogs::TabModalDialogManager::CreateForWebContents(
      raw_web_contents,
      std::make_unique<JavaScriptTabModalDialogManagerDelegateAndroid>(
          raw_web_contents));
  auto* dialog_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          raw_web_contents);
  ASSERT_NE(nullptr, dialog_manager);

  bool did_suppress = false;
  dialog_manager->RunJavaScriptDialog(
      raw_web_contents, raw_web_contents->GetPrimaryMainFrame(),
      content::JavaScriptDialogType::JAVASCRIPT_DIALOG_TYPE_ALERT,
      u"Test alert", u"",
      base::BindOnce([](bool accept, const std::u16string& user_input) {}),
      &did_suppress);

  content::WebContentsDestroyedWatcher watcher(raw_web_contents);
  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));

  content::WebContentsDelegate* delegate = raw_web_contents->GetDelegate();
  ASSERT_NE(nullptr, delegate);

  // Dialogs should be suppressed.
  EXPECT_TRUE(delegate->ShouldSuppressDialogs(raw_web_contents));

  // GetJavaScriptDialogManager should return the TabModalDialogManager.
  EXPECT_EQ(dialog_manager,
            delegate->GetJavaScriptDialogManager(raw_web_contents));

  // Advance time to allow destruction to complete cleanly and cancel dialogs.
  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(TabWebContentsDestroyerTest, NavigationSuppressionAndInterception) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));

  content::WebContentsDelegate* delegate = raw_web_contents->GetDelegate();
  ASSERT_NE(nullptr, delegate);

  // OpenURLFromTab should be suppressed (return nullptr).
  content::OpenURLParams params =
      content::OpenURLParams::CreateRendererInitiated(
          GURL("https://example.com"),
          ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK, content::Referrer(),
          raw_web_contents->GetPrimaryMainFrame()
              ->GetCurrentInitiatorNavigationState());
  EXPECT_EQ(nullptr, delegate->OpenURLFromTab(raw_web_contents, params,
                                              base::DoNothing()));

  // DidStartNavigation observer safety and stopping navigation.
  NavigationObserver observer(raw_web_contents);

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com"), raw_web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(observer.called());

  task_environment()->RunUntilIdle();
  EXPECT_FALSE(raw_web_contents->IsLoading());

  // Clean up via fast forwarding timer.
  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(TabWebContentsDestroyerTest, WindowCreationSuppression) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));

  content::WebContentsDelegate* delegate = raw_web_contents->GetDelegate();
  ASSERT_NE(nullptr, delegate);

  // Intercept window/popup creation requests.
  EXPECT_TRUE(delegate->IsWebContentsCreationOverridden(
      raw_web_contents->GetPrimaryMainFrame(),
      raw_web_contents->GetPrimaryMainFrame()->GetSiteInstance(),
      content::mojom::WindowContainerType::NORMAL, GURL("https://example.com"),
      "test_frame", GURL("https://target.example.com")));

  // Reject creation of new WebContents/popups.
  blink::mojom::WindowFeatures window_features;
  content::StoragePartitionConfig partition_config =
      content::StoragePartitionConfig::CreateDefault(profile());
  EXPECT_EQ(nullptr,
            delegate->CreateCustomWebContents(
                raw_web_contents->GetPrimaryMainFrame(),
                raw_web_contents->GetPrimaryMainFrame()->GetSiteInstance(),
                /*is_new_browsing_instance=*/true, GURL("https://example.com"),
                "test_frame", GURL("https://target.example.com"),
                ui::mojom::WindowOpenDisposition::kNewPopup, window_features,
                partition_config, /*session_storage_namespace=*/nullptr));

  task_environment()->FastForwardBy(base::Seconds(2));
}

TEST_F(TabWebContentsDestroyerTest, ActiveInstanceCountForTesting) {
  EXPECT_EQ(0, TabWebContentsDestroyer::GetActiveInstanceCountForTesting());

  TabWebContentsDestroyer::DestroyWebContents(nullptr);
  EXPECT_EQ(0, TabWebContentsDestroyer::GetActiveInstanceCountForTesting());

  std::unique_ptr<content::WebContents> web_contents_1 =
      CreateTestWebContents();
  content::WebContents* raw_web_contents_1 = web_contents_1.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents_1, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher_1(raw_web_contents_1);

  std::unique_ptr<content::WebContents> web_contents_2 =
      CreateTestWebContents();
  content::WebContents* raw_web_contents_2 = web_contents_2.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents_2, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher_2(raw_web_contents_2);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents_1));
  EXPECT_EQ(1, TabWebContentsDestroyer::GetActiveInstanceCountForTesting());

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents_2));
  EXPECT_EQ(2, TabWebContentsDestroyer::GetActiveInstanceCountForTesting());

  raw_web_contents_1->GetDelegate()->CloseContents(raw_web_contents_1);
  watcher_1.Wait();
  EXPECT_TRUE(watcher_1.IsDestroyed());
  EXPECT_FALSE(watcher_2.IsDestroyed());
  EXPECT_EQ(1, TabWebContentsDestroyer::GetActiveInstanceCountForTesting());

  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(watcher_2.IsDestroyed());
  EXPECT_EQ(0, TabWebContentsDestroyer::GetActiveInstanceCountForTesting());
}

TEST_F(TabWebContentsDestroyerTest, StopsActiveAndPendingMediaCapture) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  content::WebContents* raw_web_contents = web_contents.get();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_web_contents, GURL("https://example.com"));
  content::WebContentsDestroyedWatcher watcher(raw_web_contents);

  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();

  blink::mojom::StreamDevices audio_devices;
  audio_devices.audio_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE, "mic", "Mic");
  std::unique_ptr<content::MediaStreamUI> active_ui =
      indicator->RegisterMediaStream(raw_web_contents, audio_devices);
  bool active_stopped = false;
  active_ui->OnStarted(base::BindLambdaForTesting([&]() {
                         active_stopped = true;
                         active_ui.reset();
                       }),
                       content::MediaStreamUI::SourceCallback(),
                       /*label=*/std::string(), /*screen_capture_ids=*/{},
                       content::MediaStreamUI::StateChangeCallback());
  ASSERT_TRUE(indicator->IsCapturingAudio(raw_web_contents));

  blink::mojom::StreamDevices video_devices;
  video_devices.video_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE, "cam", "Cam");
  std::unique_ptr<content::MediaStreamUI> pending_ui =
      indicator->RegisterMediaStream(raw_web_contents, video_devices);

  TabWebContentsDestroyer::DestroyWebContents(std::move(web_contents));
  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(AsyncWebContentsDestroyerData::WillBeDestroyed(raw_web_contents));
  EXPECT_TRUE(active_stopped);
  EXPECT_FALSE(indicator->IsCapturingAudio(raw_web_contents));

  bool pending_stopped = false;
  pending_ui->OnStarted(base::BindLambdaForTesting([&]() {
                          pending_stopped = true;
                          pending_ui.reset();
                        }),
                        content::MediaStreamUI::SourceCallback(),
                        /*label=*/std::string(), /*screen_capture_ids=*/{},
                        content::MediaStreamUI::StateChangeCallback());
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(pending_stopped);
  EXPECT_FALSE(indicator->IsCapturingVideo(raw_web_contents));

  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(watcher.IsDestroyed());
}
}  // namespace tabs
