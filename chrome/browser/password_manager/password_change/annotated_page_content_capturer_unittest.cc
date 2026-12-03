// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change/annotated_page_content_capturer.h"

#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "chrome/browser/password_manager/password_change/annotated_page_content_capturer_impl.h"
#include "chrome/browser/password_manager/password_change/features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"

using ::base::test::RunOnceCallback;
using ::testing::_;
using RedactSubframes = AnnotatedPageContentCapturer::RedactSubframes;

namespace {

optimization_guide::AIPageContentResult CreatePageContentWithSubframe() {
  optimization_guide::AIPageContentResult result;
  result.proto.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main-token");
  optimization_guide::proto::ContentNode* iframe =
      result.proto.mutable_root_node()->add_children_nodes();
  iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("sub-token");
  iframe->add_children_nodes()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(42);
  result.proto.mutable_popup_window()
      ->mutable_opener_document_id()
      ->set_serialized_token("sub-token");
  return result;
}

}  // namespace

class AnnotatedPageContentCapturerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  using MockGetAIPageContentFunction = base::MockCallback<
      AnnotatedPageContentCapturer::GetAIPageContentFunction>;

  AnnotatedPageContentCapturerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    AnnotatedPageContentCapturer::SetFactoryForTesting({});
  }

  std::unique_ptr<AnnotatedPageContentCapturerImpl> CreateCapturer(
      RedactSubframes redact_subframes,
      optimization_guide::OnAIPageContentDone callback) {
    return std::make_unique<AnnotatedPageContentCapturerImpl>(
        web_contents(),
        AnnotatedPageContentCapturer::Options(
            blink::mojom::AIPageContentOptions::New(), redact_subframes),
        std::move(callback), mock_get_page_content_.Get());
  }

 protected:
  MockGetAIPageContentFunction mock_get_page_content_;
};

TEST_F(AnnotatedPageContentCapturerTest, CaptureEmptyPageContent) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());
  optimization_guide::AIPageContentResult result;
  const char kEmptyPageContentData[] = "\n\002B\000\020\002";
  result.proto.ParseFromArray(kEmptyPageContentData,
                              sizeof(kEmptyPageContentData) - 1);
  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(std::move(result)));
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();
  EXPECT_TRUE(completion_future.IsReady());
}

TEST_F(AnnotatedPageContentCapturerTest, CaptureSucceedsOnFirstLoad) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());
  optimization_guide::AIPageContentResult page_content_result;
  page_content_result.proto.mutable_root_node()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(3);
  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(std::move(page_content_result)));
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();
  EXPECT_TRUE(completion_future.IsReady());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChange.PageContentCaptureResult", true, 1);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.PasswordChange.PageContentCaptureDuration", 1);
}

TEST_F(AnnotatedPageContentCapturerTest, CaptureRetriesOnFailure) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<
                2>(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Error 1"})))
      .WillOnce(RunOnceCallback<
                2>(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Error 2"})))
      .WillOnce(RunOnceCallback<
                2>(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Error 3"})))
      .WillOnce([&](content::WebContents*,
                    blink::mojom::AIPageContentOptionsPtr,
                    optimization_guide::OnAIPageContentDone callback) {
        optimization_guide::AIPageContentResult page_content_result;
        page_content_result.proto.mutable_root_node()
            ->mutable_content_attributes()
            ->set_common_ancestor_dom_node_id(3);
        std::move(callback).Run(std::move(page_content_result));
      });

  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();

  ASSERT_TRUE(completion_future.Wait());
  EXPECT_TRUE(completion_future.Get().has_value());
}

TEST_F(AnnotatedPageContentCapturerTest, CaptureFailsAfterMaxRetries) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<
                2>(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Error 1"})))
      .WillOnce(RunOnceCallback<
                2>(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Error 2"})))
      .WillOnce(RunOnceCallback<
                2>(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Error 3"})))
      .WillOnce(RunOnceCallback<
                2>(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Error 4"})));

  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();

  ASSERT_TRUE(completion_future.Wait());
  EXPECT_FALSE(completion_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChange.PageContentCaptureResult", false, 1);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.PasswordChange.PageContentCaptureDuration", 1);
}

TEST_F(AnnotatedPageContentCapturerTest, NewLoadInvalidatesPreviousRequest) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());

  optimization_guide::OnAIPageContentDone first_request_callback;
  optimization_guide::OnAIPageContentDone second_request_callback;

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce([&](content::WebContents*,
                    blink::mojom::AIPageContentOptionsPtr,
                    optimization_guide::OnAIPageContentDone callback) {
        first_request_callback = std::move(callback);
      })
      .WillOnce([&](content::WebContents*,
                    blink::mojom::AIPageContentOptionsPtr,
                    optimization_guide::OnAIPageContentDone callback) {
        second_request_callback = std::move(callback);
      });

  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);

  capturer->DidStopLoading();
  ASSERT_TRUE(first_request_callback);

  capturer->DidStopLoading();
  ASSERT_TRUE(second_request_callback);

  // The second `DidStopLoading` should invalidate the
  // first callback from being executed.
  optimization_guide::AIPageContentResult first_page_content_result;
  first_page_content_result.proto.mutable_root_node()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(3);
  std::move(first_request_callback).Run(std::move(first_page_content_result));
  EXPECT_FALSE(completion_future.IsReady());

  optimization_guide::AIPageContentResult second_page_content_result;
  second_page_content_result.proto.mutable_root_node()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(5);
  std::move(second_request_callback).Run(std::move(second_page_content_result));
  ASSERT_TRUE(completion_future.Wait());
  EXPECT_TRUE(completion_future.Get().has_value());
}

TEST_F(AnnotatedPageContentCapturerTest, RedactsSubframesWhenEnabled) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(true), completion_future.GetCallback());

  optimization_guide::AIPageContentResult result;
  result.proto.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main-token");
  optimization_guide::proto::ContentNode* container =
      result.proto.mutable_root_node()->add_children_nodes();
  container->mutable_content_attributes()->set_common_ancestor_dom_node_id(1);
  optimization_guide::proto::ContentNode* main_button =
      container->add_children_nodes();
  main_button->mutable_content_attributes()->set_common_ancestor_dom_node_id(2);
  optimization_guide::proto::ContentNode* iframe =
      container->add_children_nodes();
  iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("sub-token");
  iframe->add_children_nodes()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(42);
  optimization_guide::proto::ContentNode* cross_site_iframe =
      container->add_children_nodes();
  cross_site_iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  cross_site_iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata()
      ->set_reason(optimization_guide::proto::IframeData::
                       RedactedFrameMetadata::REASON_CROSS_SITE);
  result.proto.mutable_popup_window()
      ->mutable_opener_document_id()
      ->set_serialized_token("sub-token");

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(std::move(result)));
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();

  ASSERT_TRUE(completion_future.IsReady());
  ASSERT_TRUE(completion_future.Get().has_value());
  const optimization_guide::proto::AnnotatedPageContent& proto =
      completion_future.Get()->proto;
  ASSERT_EQ(proto.root_node().children_nodes_size(), 1);
  const optimization_guide::proto::ContentNode& out_container =
      proto.root_node().children_nodes(0);
  ASSERT_EQ(out_container.children_nodes_size(), 3);
  EXPECT_EQ(out_container.children_nodes(0)
                .content_attributes()
                .common_ancestor_dom_node_id(),
            2);
  const optimization_guide::proto::ContentNode& out_iframe =
      out_container.children_nodes(1);
  EXPECT_FALSE(out_iframe.content_attributes().iframe_data().has_frame_data());
  ASSERT_TRUE(out_iframe.content_attributes()
                  .iframe_data()
                  .has_redacted_frame_metadata());
  EXPECT_EQ(out_iframe.content_attributes()
                .iframe_data()
                .redacted_frame_metadata()
                .reason(),
            optimization_guide::proto::IframeData::RedactedFrameMetadata::
                REASON_CROSS_ORIGIN);
  EXPECT_EQ(out_iframe.children_nodes_size(), 0);
  EXPECT_EQ(out_container.children_nodes(2)
                .content_attributes()
                .iframe_data()
                .redacted_frame_metadata()
                .reason(),
            optimization_guide::proto::IframeData::RedactedFrameMetadata::
                REASON_CROSS_SITE);
  EXPECT_FALSE(proto.has_popup_window());
}

TEST_F(AnnotatedPageContentCapturerTest, ClearsPopupWhenTokensAreEmpty) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(true), completion_future.GetCallback());

  optimization_guide::AIPageContentResult result;
  result.proto.mutable_popup_window();

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(std::move(result)));
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();

  ASSERT_TRUE(completion_future.IsReady());
  ASSERT_TRUE(completion_future.Get().has_value());
  EXPECT_FALSE(completion_future.Get()->proto.has_popup_window());
}

TEST_F(AnnotatedPageContentCapturerTest,
       KeepsMainFramePopupWhenRedactingSubframes) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(true), completion_future.GetCallback());

  optimization_guide::AIPageContentResult result;
  result.proto.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main-token");
  result.proto.mutable_popup_window()
      ->mutable_opener_document_id()
      ->set_serialized_token("main-token");

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(std::move(result)));
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();

  ASSERT_TRUE(completion_future.IsReady());
  ASSERT_TRUE(completion_future.Get().has_value());
  EXPECT_TRUE(completion_future.Get()->proto.has_popup_window());
}

TEST_F(AnnotatedPageContentCapturerTest,
       PreservesSubframesWhenRedactionDisabled) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(CreatePageContentWithSubframe()));
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();

  ASSERT_TRUE(completion_future.IsReady());
  ASSERT_TRUE(completion_future.Get().has_value());
  const optimization_guide::proto::AnnotatedPageContent& proto =
      completion_future.Get()->proto;
  ASSERT_EQ(proto.root_node().children_nodes_size(), 1);
  const optimization_guide::proto::ContentNode& iframe =
      proto.root_node().children_nodes(0);
  EXPECT_TRUE(iframe.content_attributes().iframe_data().has_frame_data());
  EXPECT_EQ(iframe.children_nodes_size(), 1);
  EXPECT_TRUE(proto.has_popup_window());
}

struct DisableRedactSubframesFeature {
  DisableRedactSubframesFeature() {
    feature_list.InitAndDisableFeature(
        password_change::features::kPasswordChangeRedactSubframes);
  }
  base::test::ScopedFeatureList feature_list;
};

// `DisableRedactSubframesFeature` must precede
// `AnnotatedPageContentCapturerTest` so `ScopedFeatureList` initializes before
// `BrowserTaskEnvironment` spawns threads.
class AnnotatedPageContentCapturerRedactDisabledTest
    : private DisableRedactSubframesFeature,
      public AnnotatedPageContentCapturerTest {};

TEST_F(AnnotatedPageContentCapturerRedactDisabledTest,
       PreservesSubframesWhenKillSwitchDisabled) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(true), completion_future.GetCallback());

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(CreatePageContentWithSubframe()));
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
  capturer->DidStopLoading();

  ASSERT_TRUE(completion_future.IsReady());
  ASSERT_TRUE(completion_future.Get().has_value());
  const optimization_guide::proto::AnnotatedPageContent& proto =
      completion_future.Get()->proto;
  ASSERT_EQ(proto.root_node().children_nodes_size(), 1);
  const optimization_guide::proto::ContentNode& iframe =
      proto.root_node().children_nodes(0);
  EXPECT_TRUE(iframe.content_attributes().iframe_data().has_frame_data());
  EXPECT_EQ(iframe.children_nodes_size(), 1);
  EXPECT_TRUE(proto.has_popup_window());
}

TEST_F(AnnotatedPageContentCapturerTest, DoesNotRecaptureAfterCompletion) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce(RunOnceCallback<2>(optimization_guide::AIPageContentResult()));
  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());
  ASSERT_TRUE(completion_future.Wait());

  // A later load must not start another extraction.
  capturer->DidStopLoading();
}

TEST_F(AnnotatedPageContentCapturerTest,
       WebContentsDestroyedCancelsPendingRetry) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  base::RunLoop capture_started;

  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce([&](content::WebContents*,
                    blink::mojom::AIPageContentOptionsPtr,
                    optimization_guide::OnAIPageContentDone callback) {
        std::move(callback).Run(
            base::unexpected(optimization_guide::AIPageContentError{
                optimization_guide::AIPageContentExtractionStatus::
                    kMainFrameNotLive,
                "Error"}));
        capture_started.Quit();
      });

  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());
  capture_started.Run();

  DeleteContents();
  capturer->DidStopLoading();
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(completion_future.IsReady());
}

TEST_F(AnnotatedPageContentCapturerTest,
       WebContentsDestroyedIgnoresInFlightCaptureResult) {
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  base::RunLoop capture_started;

  optimization_guide::OnAIPageContentDone in_flight_callback;
  EXPECT_CALL(mock_get_page_content_, Run(web_contents(), _, _))
      .WillOnce([&](content::WebContents*,
                    blink::mojom::AIPageContentOptionsPtr,
                    optimization_guide::OnAIPageContentDone callback) {
        in_flight_callback = std::move(callback);
        capture_started.Quit();
      });

  std::unique_ptr<AnnotatedPageContentCapturerImpl> capturer =
      CreateCapturer(RedactSubframes(false), completion_future.GetCallback());
  capture_started.Run();
  ASSERT_TRUE(in_flight_callback);

  DeleteContents();
  std::move(in_flight_callback)
      .Run(base::unexpected(optimization_guide::AIPageContentError{
          optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive,
          "Disconnected"}));
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(completion_future.IsReady());
}

TEST_F(AnnotatedPageContentCapturerTest,
       RetryCaptureAfterWebContentsDestroyedDoesNotCrash) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<optimization_guide::AIPageContentResultOrError>
      completion_future;
  ASSERT_FALSE(main_rfh()->IsRenderFrameLive());

  std::unique_ptr<AnnotatedPageContentCapturer> capturer =
      AnnotatedPageContentCapturer::Create(
          web_contents(),
          AnnotatedPageContentCapturer::Options(
              blink::mojom::AIPageContentOptions::New(),
              RedactSubframes(false)),
          completion_future.GetCallback());
  // Run the posted initial capture task without advancing past the 500ms retry.
  task_environment()->FastForwardBy(base::TimeDelta());
  histogram_tester.ExpectUniqueSample(
      optimization_guide::kAIPageContentExtractionStatusHistogram,
      optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive, 1);

  DeleteContents();
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(completion_future.IsReady());
}
