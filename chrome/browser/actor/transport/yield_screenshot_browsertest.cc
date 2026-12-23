// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_browsertest.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/yield_screenshot_payload.pb.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/mock_tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/codec/SkCodec.h"
#include "third_party/skia/include/codec/SkWebpDecoder.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace actor {
namespace {

class YieldScreenshotBrowserTest : public ActorKeyedServiceBrowserTest {
 public:
  YieldScreenshotBrowserTest() {
    yield_feature_list_.InitWithFeaturesAndParameters(
        {{kActorYieldScreenshotUpload, {{kYieldScreenshotTimeout.name, "30s"}}},
         {kActorTabContextUpload, {}},
         {syncer::kSyncEncryptedTabContext, {}}},
        {});
  }

  void SetUp() override {
    EnablePixelOutput();
    ActorKeyedServiceBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    ActorKeyedServiceBrowserTest::SetUpOnMainThread();
    ON_CALL(tab_context_service_, GetTrackedGaiaId).WillByDefault([this]() {
      return tracked_gaia_id_;
    });
    ON_CALL(tab_context_service_, CreateContainer)
        .WillByDefault(testing::Return(container_id_));
    ON_CALL(tab_context_service_, UploadPageContext)
        .WillByDefault([this](const sync_tab_context::ContainerId& container_id,
                              const std::string& entry_id, std::string payload,
                              base::OnceCallback<void(
                                  sync_tab_context::UploadOutcome)> callback) {
          uploaded_payload_ = std::move(payload);
          std::move(callback).Run(sync_tab_context::UploadOutcome::kSucceeded);
        });

    adapter_ = std::make_unique<ActorKeyedServiceAdapter>(
        actor_keyed_service(), NoEnterprisePolicyChecker(),
        "transport-session-1", ActuationFlowLogger::FlowSink(),
        std::make_unique<TabContextItemUploader>(&tab_context_service_));
  }

  void TearDownOnMainThread() override {
    adapter_.reset();
    ActorKeyedServiceBrowserTest::TearDownOnMainThread();
  }

 protected:
  void ExpectValidWebpYieldScreenshot(
      const proto::PauseTaskResponse& response) {
    EXPECT_EQ(response.status(), proto::PauseTaskResponse::STATUS_OK);
    ASSERT_TRUE(response.has_yield_screenshot());
    const proto::YieldScreenshot& screenshot = response.yield_screenshot();
    EXPECT_EQ(screenshot.status(), proto::YieldScreenshot::STATUS_OK);
    EXPECT_EQ(screenshot.format(), proto::YieldScreenshot::IMAGE_FORMAT_WEBP);
    EXPECT_GT(screenshot.width_px(), 0);
    EXPECT_GT(screenshot.height_px(), 0);
    EXPECT_EQ(screenshot.tab_context_item().container_id(),
              container_id_.value().AsLowercaseString());
    EXPECT_EQ(screenshot.tab_context_item().obfuscated_gaia_id(),
              tracked_gaia_id_.ToString());

    ASSERT_TRUE(uploaded_payload_.has_value());
    proto::YieldScreenshotPayload payload;
    ASSERT_TRUE(payload.ParseFromString(*uploaded_payload_));
    EXPECT_EQ(payload.format(),
              proto::YieldScreenshotPayload::IMAGE_FORMAT_WEBP);
    EXPECT_EQ(payload.width_px(), screenshot.width_px());
    EXPECT_EQ(payload.height_px(), screenshot.height_px());

    sk_sp<SkData> encoded = SkData::MakeWithoutCopy(
        payload.image_data().data(), payload.image_data().size());
    std::unique_ptr<SkCodec> codec = SkWebpDecoder::Decode(encoded, nullptr);
    ASSERT_TRUE(codec);
    const SkImageInfo info = codec->getInfo().makeColorType(kN32_SkColorType);
    EXPECT_EQ(info.width(), screenshot.width_px());
    EXPECT_EQ(info.height(), screenshot.height_px());
    SkBitmap bitmap;
    ASSERT_TRUE(bitmap.tryAllocPixels(info));
    ASSERT_EQ(codec->getPixels(info, bitmap.getPixels(), bitmap.rowBytes()),
              SkCodec::kSuccess);

    // `/actor/simple.html` fills the viewport with `lightgreen` (144, 238, 144)
    // and places text only at the top-left, so the center pixel verifies that
    // the rendered page (not a blank/solid fallback frame) was captured.
    const SkColor center =
        bitmap.getColor(bitmap.width() / 2, bitmap.height() / 2);
    constexpr int kTolerance = 24;
    EXPECT_NEAR(SkColorGetR(center), 144, kTolerance);
    EXPECT_NEAR(SkColorGetG(center), 238, kTolerance);
    EXPECT_NEAR(SkColorGetB(center), 144, kTolerance);
  }

  base::test::ScopedFeatureList yield_feature_list_;
  GaiaId tracked_gaia_id_{"test-gaia-id"};
  testing::NiceMock<sync_tab_context::MockTabContextSyncService>
      tab_context_service_;
  const sync_tab_context::ContainerId container_id_{
      base::Uuid::GenerateRandomV4()};
  std::optional<std::string> uploaded_payload_;
  std::unique_ptr<ActorKeyedServiceAdapter> adapter_;
};

IN_PROC_BROWSER_TEST_F(YieldScreenshotBrowserTest,
                       CapturesYieldScreenshotFromBackgroundedTabOnPause) {
  tabs::TabInterface* target_tab = active_tab();
  content::WebContents* target_contents = target_tab->GetContents();
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      target_contents,
      embedded_https_test_server().GetURL("/actor/simple.html")));
  content::WaitForCopyableViewInWebContents(target_contents);

  proto::StartTaskRequest start_request;
  start_request.set_capture_yield_screenshots(true);
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(
      ActorSurfaceHandle::From(target_tab->GetHandle()).raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_->StartTask(start_request, start_future.GetCallback());
  const auto& [task_id, start_response] = start_future.Get();
  ASSERT_EQ(start_response.status(), proto::StartTaskResponse::STATUS_OK);

  // Switch focus to a new foreground tab so the task's tab is backgrounded.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_NE(browser()->GetTabStripModel()->GetActiveWebContents(),
            target_contents);
  ASSERT_EQ(target_contents->GetVisibility(), content::Visibility::HIDDEN);

  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  base::test::TestFuture<
      base::expected<proto::PauseTaskResponse, proto::TaskStopped>>
      pause_future;
  adapter_->PauseTask(task_id, pause_request, pause_future.GetCallback());
  ASSERT_TRUE(pause_future.Get().has_value());
  ExpectValidWebpYieldScreenshot(pause_future.Get().value());
}

IN_PROC_BROWSER_TEST_F(YieldScreenshotBrowserTest,
                       CapturesYieldScreenshotFromHeadlessSurfaceOnPause) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Headless pages don't render on Wayland.";
  }
#endif
  ScopedHeadlessActorSurface headless =
      actor_keyed_service()->CreateHeadlessActorSurface();
  const ActorSurfaceHandle headless_handle = headless.actor_surface_handle();
  ASSERT_FALSE(headless_handle.is_null());
  content::WebContents* headless_contents =
      headless_handle.Get()->GetWebContents();
  ASSERT_TRUE(headless_contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      headless_contents,
      embedded_https_test_server().GetURL("/actor/simple.html")));
  content::WaitForCopyableViewInWebContents(headless_contents);

  proto::StartTaskRequest start_request;
  start_request.set_capture_yield_screenshots(true);
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless_handle.raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_->StartTask(start_request, start_future.GetCallback());
  const auto& [task_id, start_response] = start_future.Get();
  ASSERT_EQ(start_response.status(), proto::StartTaskResponse::STATUS_OK);
  ASSERT_EQ(start_response.bound_surfaces_size(), 1);
  EXPECT_EQ(start_response.bound_surfaces(0).execution_mode(),
            proto::TargetSurface::HEADLESS);

  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  base::test::TestFuture<
      base::expected<proto::PauseTaskResponse, proto::TaskStopped>>
      pause_future;
  adapter_->PauseTask(task_id, pause_request, pause_future.GetCallback());
  ASSERT_TRUE(pause_future.Get().has_value());
  ExpectValidWebpYieldScreenshot(pause_future.Get().value());
}

}  // namespace
}  // namespace actor
