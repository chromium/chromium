// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_media_capture_controller.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "url/gurl.h"

namespace android_webview {
namespace {

using ::blink::mojom::MediaStreamType;
using ::testing::ElementsAre;

constexpr int kNone = AwMediaCaptureController::kMediaNone;
constexpr int kAudio = AwMediaCaptureController::kMediaAudio;
constexpr int kVideo = AwMediaCaptureController::kMediaVideo;
using StateEvent = std::pair<std::string, int>;

class AwMediaCaptureControllerTest : public testing::Test {
 protected:
  void SetUp() override {
    content_client_initializer_ =
        std::make_unique<content::TestContentClientInitializer>();
    browser_context_ = std::make_unique<content::TestBrowserContext>();
    browser_context_->set_is_off_the_record(true);
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL("https://example.com/page"));

    controller_ =
        std::make_unique<AwMediaCaptureController>(web_contents_.get());
    controller_->SetStateChangedCallback(
        base::BindLambdaForTesting([this](const std::string& url, int types) {
          events_.emplace_back(url, types);
        }));
  }

  void TearDown() override {
    controller_.reset();
    web_contents_.reset();
    browser_context_->ForEachLoadedStoragePartition(
        [](content::StoragePartition* partition) {
          if (partition->IsNetworkContextInitialized()) {
            partition->FlushNetworkInterfaceForTesting();
          }
        });
    browser_context_.reset();
    for (int i = 0; i < 4; ++i) {
      if (content::GetNetworkTaskRunner()) {
        base::RunLoop loop;
        content::GetNetworkTaskRunner()->PostTaskAndReply(
            FROM_HERE, base::DoNothing(), loop.QuitClosure());
        loop.Run();
      }
      if (auto* pool = base::ThreadPoolInstance::Get()) {
        pool->FlushForTesting();
      }
      base::RunLoop ui_loop;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, ui_loop.QuitClosure());
      ui_loop.Run();
    }
    content_client_initializer_.reset();
  }

  std::unique_ptr<content::MediaStreamUI> Register(int request_id,
                                                   bool audio,
                                                   bool video) {
    blink::mojom::StreamDevices devices;
    if (audio) {
      devices.audio_device = blink::MediaStreamDevice(
          MediaStreamType::DEVICE_AUDIO_CAPTURE, "mic", "Mic");
    }
    if (video) {
      devices.video_device = blink::MediaStreamDevice(
          MediaStreamType::DEVICE_VIDEO_CAPTURE, "cam", "Cam");
    }
    return controller_->RegisterMediaStream(rfh_id_, request_id, devices);
  }

  static void Start(content::MediaStreamUI& ui,
                    base::RepeatingClosure stop = base::DoNothing()) {
    ui.OnStarted(std::move(stop), {}, "label", {}, {});
  }

  const content::GlobalRenderFrameHostId rfh_id_{1, 2};
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<content::TestContentClientInitializer>
      content_client_initializer_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<AwMediaCaptureController> controller_;
  std::vector<StateEvent> events_;
};

TEST_F(AwMediaCaptureControllerTest, StreamLifecycleAndTrackUpdates) {
  auto ui = Register(/*request_id=*/10, /*audio=*/true, /*video=*/true);
  ASSERT_TRUE(ui);
  EXPECT_EQ(kNone, controller_->GetActiveMediaTypes());

  Start(*ui);
  Start(*ui);  // Duplicate OnStarted() is ignored.
  controller_->OnMediaRequestStateChanged(rfh_id_, 10,
                                          MediaStreamType::DEVICE_VIDEO_CAPTURE,
                                          content::MEDIA_REQUEST_STATE_CLOSING);
  controller_->OnMediaRequestStateChanged(rfh_id_, 10,
                                          MediaStreamType::DEVICE_AUDIO_CAPTURE,
                                          content::MEDIA_REQUEST_STATE_CLOSING);
  ui.reset();  // Must not emit a duplicate kMediaNone.

  EXPECT_THAT(
      events_,
      ElementsAre(StateEvent{"https://example.com/page", kAudio | kVideo},
                  StateEvent{"https://example.com/page", kAudio},
                  StateEvent{"", kNone}));
}

TEST_F(AwMediaCaptureControllerTest, StopStopsStartedAndPendingStreams) {
  auto ui1 = Register(/*request_id=*/1, /*audio=*/true, /*video=*/false);
  auto ui2 = Register(/*request_id=*/2, /*audio=*/false, /*video=*/true);
  int stop1_calls = 0;
  int stop2_calls = 0;

  Start(*ui1, base::BindLambdaForTesting([&] {
    ++stop1_calls;
    ui1.reset();
  }));
  controller_->StopMediaCapture();
  // A stream that starts after StopMediaCapture() is stopped immediately.
  Start(*ui2, base::BindLambdaForTesting([&] { ++stop2_calls; }));

  EXPECT_EQ(1, stop1_calls);
  EXPECT_EQ(1, stop2_calls);
  EXPECT_THAT(events_,
              ElementsAre(StateEvent{"https://example.com/page", kAudio},
                          StateEvent{"", kNone}));
}

TEST_F(AwMediaCaptureControllerTest, NavigationAndDestruction) {
  auto ui1 = Register(/*request_id=*/1, /*audio=*/true, /*video=*/true);
  Start(*ui1);
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://example.com/page#section"));
  // Committed cross-document navigation clears streams before async teardown so
  // late track updates cannot emit the new page's URL.
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://other.example/next"));
  controller_->OnMediaRequestStateChanged(rfh_id_, 1,
                                          MediaStreamType::DEVICE_VIDEO_CAPTURE,
                                          content::MEDIA_REQUEST_STATE_CLOSING);
  ui1.reset();

  auto ui2 = Register(/*request_id=*/2, /*audio=*/true, /*video=*/false);
  Start(*ui2);
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents_.get(), GURL("https://fail.example/"), net::ERR_FAILED);
  ui2.reset();

  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://example.com/after"));
  auto ui3 = Register(/*request_id=*/3, /*audio=*/true, /*video=*/false);
  Start(*ui3);
  controller_.reset();

  EXPECT_THAT(
      events_,
      ElementsAre(
          StateEvent{"https://example.com/page", kAudio | kVideo},
          StateEvent{"https://example.com/page#section", kAudio | kVideo},
          StateEvent{"", kNone},
          StateEvent{"https://other.example/next", kAudio},
          StateEvent{"", kNone},
          StateEvent{"https://example.com/after", kAudio},
          StateEvent{"", kNone}));
}

}  // namespace
}  // namespace android_webview
