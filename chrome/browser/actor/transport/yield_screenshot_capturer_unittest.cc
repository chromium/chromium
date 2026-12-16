// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/yield_screenshot_payload.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/mock_tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace actor {
namespace {

base::test::ScopedFeatureList MakeYieldScreenshotFeatureList() {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{kActorYieldScreenshotUpload, kActorTabContextUpload,
                            syncer::kSyncEncryptedTabContext},
      /*disabled_features=*/{});
  return features;
}

base::test::ScopedFeatureList MakeYieldScreenshotDisabledFeatureList() {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{kActorTabContextUpload,
                            syncer::kSyncEncryptedTabContext},
      /*disabled_features=*/{kActorYieldScreenshotUpload});
  return features;
}

base::test::ScopedFeatureList MakeYieldScreenshotInvalidParamsFeatureList() {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {{kActorYieldScreenshotUpload,
        {{kYieldScreenshotTimeout.name, "0ms"},
         {kYieldScreenshotMaxWidthPx.name, "0"},
         {kYieldScreenshotMaxHeightPx.name, "-1"}}},
       {kActorTabContextUpload, {}},
       {syncer::kSyncEncryptedTabContext, {}}},
      {});
  return features;
}

struct CapturedFetchOptions {
  std::optional<page_content_annotations::ScreenshotOptions> screenshot_options;
  bool has_apc = false;
  uint32_t inner_text_bytes_limit = 0;
  bool has_pdf = false;
};

struct CapturedUpload {
  sync_tab_context::ContainerId container_id;
  std::string entry_id;
  std::string payload;
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> callback;
};

page_content_annotations::FetchPageContextResultCallbackArg
MakeScreenshotFetchResult(std::vector<uint8_t> bytes,
                          std::string mime_type = "image/webp",
                          gfx::Size dimensions = gfx::Size(1280, 720)) {
  auto result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  page_content_annotations::ScreenshotResult screenshot(dimensions);
  screenshot.screenshot_data = std::move(bytes);
  screenshot.mime_type = std::move(mime_type);
  result->screenshot_result = std::move(screenshot);
  return base::ok(std::move(result));
}

class YieldScreenshotCapturerTest : public testing::Test {
 public:
  explicit YieldScreenshotCapturerTest(
      base::test::ScopedFeatureList feature_list =
          MakeYieldScreenshotFeatureList())
      : feature_list_(std::move(feature_list)),
        profile_(TestingProfile::Builder().Build()),
        web_contents_(
            content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                              nullptr)) {
    content::WebContentsTester::For(web_contents_.get())
        ->SetLastCommittedURL(GURL("https://example.com"));
    ON_CALL(tab_context_service_, GetTrackedGaiaId).WillByDefault([this]() {
      return tracked_gaia_id_;
    });
    ON_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
        .WillByDefault(testing::Return(container_id_));
    ON_CALL(tab_context_service_, UploadPageContext)
        .WillByDefault(
            [this](const sync_tab_context::ContainerId& container_id,
                   const std::string& entry_id, std::string payload,
                   base::OnceCallback<void(sync_tab_context::UploadOutcome)>
                       callback) {
              upload_ = CapturedUpload{container_id, entry_id,
                                       std::move(payload), std::move(callback)};
            });
    uploader_ = std::make_unique<TabContextItemUploader>(&tab_context_service_);
    capturer_ = CreateCapturer(uploader_.get());
  }

  std::unique_ptr<YieldScreenshotCapturer> CreateCapturer(
      TabContextItemUploader* uploader) {
    return std::make_unique<YieldScreenshotCapturer>(
        uploader,
        base::BindLambdaForTesting(
            [this](content::WebContents&,
                   const page_content_annotations::FetchPageContextOptions&
                       options,
                   page_content_annotations::FetchPageContextResultCallback
                       callback) {
              last_fetch_options_ = CapturedFetchOptions{
                  .screenshot_options = options.screenshot_options,
                  .has_apc = !options.annotated_page_content_options.is_null(),
                  .inner_text_bytes_limit = options.inner_text_bytes_limit,
                  .has_pdf = options.pdf_options.has_value(),
              };
              pending_fetch_callback_ = std::move(callback);
            }));
  }

  proto::YieldScreenshot CaptureAndCompleteWith(
      page_content_annotations::FetchPageContextResultCallbackArg fetch_result,
      std::optional<sync_tab_context::UploadOutcome> upload_outcome =
          std::nullopt,
      YieldScreenshotCapturer* capturer = nullptr) {
    if (!capturer) {
      capturer = capturer_.get();
    }
    base::test::TestFuture<proto::YieldScreenshot> future;
    capturer->CaptureAndUpload(web_contents_.get(), future.GetCallback());
    EXPECT_TRUE(pending_fetch_callback_);
    std::move(pending_fetch_callback_).Run(std::move(fetch_result));
    if (upload_outcome) {
      EXPECT_TRUE(upload_.has_value());
      std::move(upload_->callback).Run(*upload_outcome);
    }
    return future.Take();
  }

 protected:
  // Must be initialized before `task_environment_` starts thread-pool threads.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  GaiaId tracked_gaia_id_{"test-gaia-id"};
  testing::NiceMock<sync_tab_context::MockTabContextSyncService>
      tab_context_service_;
  const sync_tab_context::ContainerId container_id_{
      base::Uuid::GenerateRandomV4()};
  std::optional<CapturedFetchOptions> last_fetch_options_;
  page_content_annotations::FetchPageContextResultCallback
      pending_fetch_callback_;
  std::optional<CapturedUpload> upload_;
  std::unique_ptr<TabContextItemUploader> uploader_;
  std::unique_ptr<YieldScreenshotCapturer> capturer_;
  base::HistogramTester histograms_;
};

TEST_F(YieldScreenshotCapturerTest, CapturesAndUploadsYieldScreenshotAfterAck) {
  base::test::TestFuture<void> lock_released;
  base::test::TestFuture<proto::YieldScreenshot> future;
  const YieldScreenshotCapturer::RequestId request_id =
      capturer_->CaptureAndUpload(
          web_contents_.get(), future.GetCallback(),
          base::ScopedClosureRunner(lock_released.GetCallback()));
  EXPECT_NE(request_id, YieldScreenshotCapturer::kInvalidRequestId);
  EXPECT_FALSE(lock_released.IsReady());

  ASSERT_TRUE(last_fetch_options_.has_value());
  ASSERT_TRUE(last_fetch_options_->screenshot_options.has_value());
  EXPECT_FALSE(last_fetch_options_->screenshot_options->capture_full_page());
  EXPECT_FALSE(last_fetch_options_->screenshot_options->use_paint_preview());
  EXPECT_TRUE(last_fetch_options_->screenshot_options
                  ->is_screenshot_allowed_callback());
  EXPECT_FALSE(last_fetch_options_->has_apc);
  EXPECT_EQ(last_fetch_options_->inner_text_bytes_limit, 0u);
  EXPECT_FALSE(last_fetch_options_->has_pdf);
  const auto& collection_options =
      last_fetch_options_->screenshot_options->screenshot_collection_options();
  ASSERT_TRUE(collection_options.has_value());
  EXPECT_EQ(collection_options->max_width, 1280);
  EXPECT_EQ(collection_options->max_height, 1280);
  EXPECT_EQ(collection_options->screenshot_image_format,
            page_content_annotations::ScreenshotOptions::ScreenshotImageFormat::
                kWebp);
  EXPECT_EQ(collection_options->screenshot_compression_quality,
            page_content_annotations::ScreenshotOptions::
                ScreenshotCompressionQuality::kHigh);

  ASSERT_TRUE(pending_fetch_callback_);
  std::move(pending_fetch_callback_)
      .Run(MakeScreenshotFetchResult({'R', 'I', 'F', 'F', 'w', 'e', 'b', 'p'},
                                     "image/webp", gfx::Size(1280, 720)));
  EXPECT_TRUE(lock_released.IsReady());
  ASSERT_TRUE(upload_.has_value());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(upload_->container_id, container_id_);

  proto::YieldScreenshotPayload uploaded_payload;
  ASSERT_TRUE(uploaded_payload.ParseFromString(upload_->payload));
  EXPECT_EQ(uploaded_payload.image_data(), "RIFFwebp");
  EXPECT_EQ(uploaded_payload.format(),
            proto::YieldScreenshotPayload::IMAGE_FORMAT_WEBP);
  EXPECT_EQ(uploaded_payload.width_px(), 1280);
  EXPECT_EQ(uploaded_payload.height_px(), 720);
  EXPECT_FALSE(uploaded_payload.has_expire_time());

  std::move(upload_->callback).Run(sync_tab_context::UploadOutcome::kSucceeded);

  const proto::YieldScreenshot& screenshot = future.Get();
  EXPECT_EQ(screenshot.status(), proto::YieldScreenshot::STATUS_OK);
  EXPECT_EQ(screenshot.format(), proto::YieldScreenshot::IMAGE_FORMAT_WEBP);
  EXPECT_EQ(screenshot.width_px(), 1280);
  EXPECT_EQ(screenshot.height_px(), 720);
  EXPECT_EQ(screenshot.expiration_timestamp_sec(), 0);
  const proto::TabContextItemRef& item = screenshot.tab_context_item();
  EXPECT_EQ(item.encryption_scheme(),
            proto::TabContextItemRef::ENCRYPTION_SCHEME_TAB_CONTEXT);
  EXPECT_EQ(item.container_id(), container_id_.value().AsLowercaseString());
  EXPECT_EQ(item.item_id(), upload_->entry_id);
  EXPECT_TRUE(base::Uuid::ParseLowercase(item.item_id()).is_valid());
  EXPECT_EQ(item.obfuscated_gaia_id(), tracked_gaia_id_.ToString());
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kOk, 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.PayloadSizeBytes", 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.CaptureDuration", 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.UploadDuration", 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.TotalDuration", 1);
}

TEST_F(YieldScreenshotCapturerTest,
       ReportsDisabledWhenUploaderServiceOrAccountUnavailable) {
  // Null uploader.
  {
    std::unique_ptr<YieldScreenshotCapturer> null_uploader_capturer =
        CreateCapturer(/*uploader=*/nullptr);
    base::test::TestFuture<proto::YieldScreenshot> future;
    EXPECT_EQ(null_uploader_capturer->CaptureAndUpload(web_contents_.get(),
                                                       future.GetCallback()),
              YieldScreenshotCapturer::kInvalidRequestId);
    EXPECT_EQ(future.Get().status(), proto::YieldScreenshot::STATUS_DISABLED);
    EXPECT_FALSE(pending_fetch_callback_);
  }

  // Missing `TabContextSyncService`.
  {
    TabContextItemUploader uploader_without_service(
        /*tab_context_sync_service=*/nullptr);
    std::unique_ptr<YieldScreenshotCapturer> capturer_without_service =
        CreateCapturer(&uploader_without_service);
    base::test::TestFuture<proto::YieldScreenshot> future;
    EXPECT_EQ(capturer_without_service->CaptureAndUpload(web_contents_.get(),
                                                         future.GetCallback()),
              YieldScreenshotCapturer::kInvalidRequestId);
    EXPECT_EQ(future.Get().status(), proto::YieldScreenshot::STATUS_DISABLED);
    EXPECT_FALSE(pending_fetch_callback_);
  }

  // No tracked Sync account.
  {
    tracked_gaia_id_ = GaiaId();
    base::test::TestFuture<proto::YieldScreenshot> future;
    EXPECT_EQ(
        capturer_->CaptureAndUpload(web_contents_.get(), future.GetCallback()),
        YieldScreenshotCapturer::kInvalidRequestId);
    EXPECT_EQ(future.Get().status(), proto::YieldScreenshot::STATUS_DISABLED);
    EXPECT_FALSE(pending_fetch_callback_);
  }
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kDisabled, 3);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.TotalDuration", 0);
}

TEST_F(YieldScreenshotCapturerTest,
       ReportsNotEligibleForNullCrashedOrInternalChromeUrl) {
  // Null WebContents (releases any caller-supplied lock before callback runs).
  {
    base::test::TestFuture<void> lock_released;
    bool lock_released_before_callback = false;
    std::optional<proto::YieldScreenshot::Status> status;
    EXPECT_EQ(capturer_->CaptureAndUpload(
                  /*web_contents=*/nullptr,
                  base::BindLambdaForTesting(
                      [&lock_released, &lock_released_before_callback,
                       &status](proto::YieldScreenshot screenshot) {
                        lock_released_before_callback = lock_released.IsReady();
                        status = screenshot.status();
                      }),
                  base::ScopedClosureRunner(lock_released.GetCallback())),
              YieldScreenshotCapturer::kInvalidRequestId);
    EXPECT_TRUE(lock_released_before_callback);
    EXPECT_EQ(status, proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
    EXPECT_FALSE(pending_fetch_callback_);
  }

  content::WebContentsTester* tester =
      content::WebContentsTester::For(web_contents_.get());
  ASSERT_TRUE(tester);

  // Internal chrome:// page rejected before starting screenshot capture.
  tester->SetLastCommittedURL(GURL("chrome://settings"));
  {
    base::test::TestFuture<proto::YieldScreenshot> future;
    EXPECT_EQ(
        capturer_->CaptureAndUpload(web_contents_.get(), future.GetCallback()),
        YieldScreenshotCapturer::kInvalidRequestId);
    EXPECT_EQ(future.Get().status(),
              proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
    EXPECT_FALSE(pending_fetch_callback_);
  }

  // Regular https:// page starts capture, and the mid-capture eligibility
  // callback rejects internal or extension URLs if the tab navigates.
  tester->SetLastCommittedURL(GURL("https://example.com"));
  base::test::TestFuture<proto::YieldScreenshot> web_future;
  const YieldScreenshotCapturer::RequestId request_id =
      capturer_->CaptureAndUpload(web_contents_.get(),
                                  web_future.GetCallback());
  EXPECT_NE(request_id, YieldScreenshotCapturer::kInvalidRequestId);
  ASSERT_TRUE(pending_fetch_callback_);
  ASSERT_TRUE(last_fetch_options_.has_value());
  ASSERT_TRUE(last_fetch_options_->screenshot_options.has_value());
  const auto& allowed_cb =
      last_fetch_options_->screenshot_options->is_screenshot_allowed_callback();
  ASSERT_TRUE(allowed_cb);
  EXPECT_TRUE(allowed_cb.Run(web_contents_.get()));
  tester->SetLastCommittedURL(GURL("chrome://password-manager"));
  EXPECT_FALSE(allowed_cb.Run(web_contents_.get()));
  tester->SetLastCommittedURL(
      GURL("chrome-extension://abcdefghijklmnop/popup.html"));
  EXPECT_FALSE(allowed_cb.Run(web_contents_.get()));
  capturer_->Cancel(request_id);
  EXPECT_EQ(web_future.Get().status(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kNotEligible,
      3);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.TotalDuration", 1);
}

TEST_F(YieldScreenshotCapturerTest,
       PropagatesPayloadSerializationErrorWithoutUploading) {
  EXPECT_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
      .Times(0);
  EXPECT_CALL(tab_context_service_, UploadPageContext).Times(0);

  proto::YieldScreenshot result =
      CaptureAndCompleteWith(MakeScreenshotFetchResult(/*bytes=*/{}));
  EXPECT_EQ(result.status(), proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_FALSE(result.has_tab_context_item());
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kCaptureFailed,
      1);
}

TEST_F(YieldScreenshotCapturerTest, ReportsUploadAndContainerCreationFailures) {
  EXPECT_EQ(CaptureAndCompleteWith(MakeScreenshotFetchResult({'a'}),
                                   sync_tab_context::UploadOutcome::kFailed)
                .status(),
            proto::YieldScreenshot::STATUS_UPLOAD_FAILED);

  EXPECT_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
      .WillOnce(testing::Return(std::nullopt));
  EXPECT_CALL(tab_context_service_, UploadPageContext).Times(0);
  EXPECT_EQ(CaptureAndCompleteWith(MakeScreenshotFetchResult({'a'})).status(),
            proto::YieldScreenshot::STATUS_UPLOAD_FAILED);
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kUploadFailed,
      2);
}

TEST_F(YieldScreenshotCapturerTest,
       ReportsUploadFailedWhenTrackedAccountChangesInFlight) {
  base::test::TestFuture<proto::YieldScreenshot> future;
  capturer_->CaptureAndUpload(web_contents_.get(), future.GetCallback());
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
  ASSERT_TRUE(upload_.has_value());
  tracked_gaia_id_ = GaiaId();
  std::move(upload_->callback).Run(sync_tab_context::UploadOutcome::kSucceeded);
  EXPECT_EQ(future.Get().status(),
            proto::YieldScreenshot::STATUS_UPLOAD_FAILED);
  EXPECT_FALSE(future.Get().has_tab_context_item());
}

TEST_F(YieldScreenshotCapturerTest, TimesOutWhenCaptureDoesNotComplete) {
  base::test::TestFuture<proto::YieldScreenshot> future;
  capturer_->CaptureAndUpload(web_contents_.get(), future.GetCallback());
  ASSERT_TRUE(pending_fetch_callback_);

  task_environment_.FastForwardBy(kYieldScreenshotTimeout.Get());
  EXPECT_EQ(future.Get().status(), proto::YieldScreenshot::STATUS_TIMED_OUT);

  // Late fetch completion is ignored.
  EXPECT_CALL(tab_context_service_, UploadPageContext).Times(0);
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kTimedOut, 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.CaptureDuration", 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.TotalDuration", 1);
}

TEST_F(YieldScreenshotCapturerTest, TimesOutWhenUploadIsNotAcknowledged) {
  base::test::TestFuture<proto::YieldScreenshot> future;
  capturer_->CaptureAndUpload(web_contents_.get(), future.GetCallback());
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
  ASSERT_TRUE(upload_.has_value());
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(kYieldScreenshotTimeout.Get());
  EXPECT_EQ(future.Get().status(), proto::YieldScreenshot::STATUS_TIMED_OUT);
  EXPECT_FALSE(future.Get().has_tab_context_item());

  // Late ack is ignored after timeout.
  std::move(upload_->callback).Run(sync_tab_context::UploadOutcome::kSucceeded);
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kTimedOut, 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.UploadDuration", 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.TotalDuration", 1);
}

TEST_F(YieldScreenshotCapturerTest,
       CreatesFreshContainerPerCaptureAndSupportsSharedContainer) {
  const sync_tab_context::ContainerId second_container(
      base::Uuid::GenerateRandomV4());
  const sync_tab_context::ContainerId shared_container_id(
      base::Uuid::GenerateRandomV4());
  EXPECT_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
      .WillOnce(testing::Return(container_id_))
      .WillOnce(testing::Return(second_container))
      .WillOnce(testing::Return(shared_container_id));

  const proto::YieldScreenshot first =
      CaptureAndCompleteWith(MakeScreenshotFetchResult({'a'}),
                             sync_tab_context::UploadOutcome::kSucceeded);
  const proto::YieldScreenshot second =
      CaptureAndCompleteWith(MakeScreenshotFetchResult({'b'}),
                             sync_tab_context::UploadOutcome::kSucceeded);
  EXPECT_EQ(first.tab_context_item().container_id(),
            container_id_.value().AsLowercaseString());
  EXPECT_EQ(second.tab_context_item().container_id(),
            second_container.value().AsLowercaseString());

  base::expected<TabContextItemUploader::Container, TabContextUploadError>
      shared_container = uploader_->CreateContainer();
  ASSERT_TRUE(shared_container.has_value());
  base::test::TestFuture<proto::YieldScreenshot> shared_future;
  capturer_->CaptureAndUpload(web_contents_.get(), shared_future.GetCallback(),
                              /*capture_count_lock=*/{}, *shared_container);
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'c'}));
  std::move(upload_->callback).Run(sync_tab_context::UploadOutcome::kSucceeded);
  EXPECT_EQ(shared_future.Get().tab_context_item().container_id(),
            shared_container_id.value().AsLowercaseString());
}

TEST_F(YieldScreenshotCapturerTest,
       CancelFinishesInFlightCaptureAsNotEligibleAndReleasesLock) {
  base::test::TestFuture<void> lock_released;
  base::test::TestFuture<proto::YieldScreenshot> future;
  const YieldScreenshotCapturer::RequestId request_id =
      capturer_->CaptureAndUpload(
          web_contents_.get(), future.GetCallback(),
          base::ScopedClosureRunner(lock_released.GetCallback()));
  ASSERT_NE(request_id, YieldScreenshotCapturer::kInvalidRequestId);
  ASSERT_TRUE(pending_fetch_callback_);
  EXPECT_FALSE(lock_released.IsReady());

  EXPECT_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
      .Times(0);
  EXPECT_CALL(tab_context_service_, UploadPageContext).Times(0);

  capturer_->Cancel(YieldScreenshotCapturer::kInvalidRequestId);
  EXPECT_FALSE(future.IsReady());

  capturer_->Cancel(request_id);
  EXPECT_TRUE(lock_released.IsReady());
  EXPECT_EQ(future.Get().status(), proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_FALSE(future.Get().has_tab_context_item());

  // Cancelling again or completing the late fetch is a no-op.
  capturer_->Cancel(request_id);
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
}

TEST_F(YieldScreenshotCapturerTest,
       DoesNotRunCallbackAfterCapturerDestruction) {
  base::test::TestFuture<proto::YieldScreenshot> future;
  base::test::TestFuture<void> lock_released;
  capturer_->CaptureAndUpload(
      web_contents_.get(), future.GetCallback(),
      base::ScopedClosureRunner(lock_released.GetCallback()));

  capturer_.reset();
  EXPECT_TRUE(lock_released.IsReady());
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
  task_environment_.FastForwardBy(kYieldScreenshotTimeout.Get());
  EXPECT_FALSE(future.IsReady());
}

TEST_F(YieldScreenshotCapturerTest,
       HandlesCapturerDestructionDuringSynchronousFetchCompletion) {
  std::optional<proto::YieldScreenshot::Status> status;
  std::unique_ptr<YieldScreenshotCapturer> capturer;
  capturer = std::make_unique<YieldScreenshotCapturer>(
      uploader_.get(),
      base::BindRepeating(
          [](content::WebContents&,
             const page_content_annotations::FetchPageContextOptions&,
             page_content_annotations::FetchPageContextResultCallback
                 callback) {
            auto result = std::make_unique<
                page_content_annotations::FetchPageContextResult>();
            result->screenshot_result =
                base::unexpected(page_content_annotations::ScreenshotError{
                    page_content_annotations::ScreenshotCaptureStatus::
                        kNoViewOrSurface,
                    "no surface"});
            std::move(callback).Run(base::ok(std::move(result)));
          }));

  const YieldScreenshotCapturer::RequestId request_id =
      capturer->CaptureAndUpload(
          web_contents_.get(),
          base::BindLambdaForTesting(
              [&capturer, &status](proto::YieldScreenshot screenshot) {
                status = screenshot.status();
                capturer.reset();
              }));
  EXPECT_EQ(request_id, YieldScreenshotCapturer::kInvalidRequestId);
  EXPECT_EQ(capturer, nullptr);
  EXPECT_EQ(status, proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
}

class YieldScreenshotCapturerDisabledTest : public YieldScreenshotCapturerTest {
 public:
  YieldScreenshotCapturerDisabledTest()
      : YieldScreenshotCapturerTest(MakeYieldScreenshotDisabledFeatureList()) {}
};

TEST_F(YieldScreenshotCapturerDisabledTest,
       ReportsDisabledWhenFeatureDisabled) {
  base::test::TestFuture<void> lock_released;
  bool lock_released_before_callback = false;
  std::optional<proto::YieldScreenshot::Status> status;
  EXPECT_EQ(capturer_->CaptureAndUpload(
                web_contents_.get(),
                base::BindLambdaForTesting(
                    [&lock_released, &lock_released_before_callback,
                     &status](proto::YieldScreenshot screenshot) {
                      lock_released_before_callback = lock_released.IsReady();
                      status = screenshot.status();
                    }),
                base::ScopedClosureRunner(lock_released.GetCallback())),
            YieldScreenshotCapturer::kInvalidRequestId);
  EXPECT_TRUE(lock_released_before_callback);
  EXPECT_EQ(status, proto::YieldScreenshot::STATUS_DISABLED);
  EXPECT_FALSE(pending_fetch_callback_);
  histograms_.ExpectUniqueSample(
      "Actor.YieldScreenshot.Status",
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics::kDisabled, 1);
  histograms_.ExpectTotalCount("Actor.YieldScreenshot.TotalDuration", 0);
}

class YieldScreenshotCapturerInvalidParamsTest
    : public YieldScreenshotCapturerTest {
 public:
  YieldScreenshotCapturerInvalidParamsTest()
      : YieldScreenshotCapturerTest(
            MakeYieldScreenshotInvalidParamsFeatureList()) {}
};

TEST_F(YieldScreenshotCapturerInvalidParamsTest,
       FallsBackToDefaultFinchParamsWhenNonPositive) {
  base::test::TestFuture<proto::YieldScreenshot> future;
  capturer_->CaptureAndUpload(web_contents_.get(), future.GetCallback());

  ASSERT_TRUE(last_fetch_options_.has_value());
  const auto& collection_options =
      last_fetch_options_->screenshot_options->screenshot_collection_options();
  ASSERT_TRUE(collection_options.has_value());
  EXPECT_EQ(collection_options->max_width, 1280);
  EXPECT_EQ(collection_options->max_height, 1280);

  task_environment_.FastForwardBy(base::Milliseconds(1999));
  EXPECT_FALSE(future.IsReady());
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_EQ(future.Get().status(), proto::YieldScreenshot::STATUS_TIMED_OUT);
}

}  // namespace
}  // namespace actor
