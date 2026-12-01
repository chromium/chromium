// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/suggestions/contextual_cueing_page_data.h"

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_enums.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/l10n/l10n_util.h"

namespace glic {

class ContextualCueingPageDataTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    web_contents_ = CreateTestWebContents();
  }

  void TearDown() override {
    web_contents_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

#if BUILDFLAG(ENABLE_PDF)
  void InvokePdfPageCountReceived(size_t page_count) {
    auto* page_data =
        ContextualCueingPageData::GetForPage(web_contents_->GetPrimaryPage());
    page_data->OnPdfPageCountReceived(
        pdf::mojom::PdfListener::GetPdfBytesStatus::kSuccess, {}, page_count);
  }
#endif

 protected:
  std::unique_ptr<content::WebContents> web_contents_;
};

TEST_F(ContextualCueingPageDataTest, Basic) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("basic label");
  config->set_dynamic_cue_label("should not use this label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(l10n_util::GetStringUTF8(
                IDS_GLIC_BUTTON_ENTRYPOINT_ASK_ABOUT_THIS_PAGE_LABEL),
            future.Get().value().cue_label);
  EXPECT_FALSE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTest, EarlyDestruction) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("basic label");
  // Use a page content condition to prevent the callback from being invoked
  // immediately.
  auto* condition = config->add_conditions();
  condition->set_signal(
      optimization_guide::proto::ContextualCueingClientSignal::
          CONTEXTUAL_CUEING_CLIENT_SIGNAL_CONTENT_LENGTH_WORD_COUNT);
  condition->set_cueing_operator(
      optimization_guide::proto::ContextualCueingOperator::
          CONTEXTUAL_CUEING_OPERATOR_GREATER_THAN_OR_EQUAL_TO);
  condition->set_int64_threshold(1000);

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ContextualCueingPageData::DeleteForPage(web_contents_->GetPrimaryPage());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(NudgeDecision::kNudgeDecisionInterrupted, future.Get().error());
}

TEST_F(ContextualCueingPageDataTest, NonPdfPageFails) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("basic label");
  auto* pdf_condition = config->add_conditions();
  pdf_condition->set_cueing_operator(
      optimization_guide::proto::ContextualCueingOperator::
          CONTEXTUAL_CUEING_OPERATOR_GREATER_THAN_OR_EQUAL_TO);
  pdf_condition->set_int64_threshold(2);

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get().error(), glic::NudgeDecision::kClientConditionsUnmet);
}

#if BUILDFLAG(ENABLE_PDF)
TEST_F(ContextualCueingPageDataTest, PdfPageCountFails) {
  content::WebContentsTester::For(web_contents_.get())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("pdf label");
  auto* pdf_condition = config->add_conditions();
  pdf_condition->set_signal(optimization_guide::proto::
                                CONTEXTUAL_CUEING_CLIENT_SIGNAL_PDF_PAGE_COUNT);
  pdf_condition->set_cueing_operator(
      optimization_guide::proto::ContextualCueingOperator::
          CONTEXTUAL_CUEING_OPERATOR_GREATER_THAN_OR_EQUAL_TO);
  pdf_condition->set_int64_threshold(2);

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  InvokePdfPageCountReceived(1);

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get().error(), glic::NudgeDecision::kClientConditionsUnmet);
}

TEST_F(ContextualCueingPageDataTest, PdfPageCountPasses) {
  content::WebContentsTester::For(web_contents_.get())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("pdf label");
  auto* pdf_condition = config->add_conditions();
  pdf_condition->set_signal(optimization_guide::proto::
                                CONTEXTUAL_CUEING_CLIENT_SIGNAL_PDF_PAGE_COUNT);
  pdf_condition->set_cueing_operator(
      optimization_guide::proto::ContextualCueingOperator::
          CONTEXTUAL_CUEING_OPERATOR_GREATER_THAN_OR_EQUAL_TO);
  pdf_condition->set_int64_threshold(2);

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  InvokePdfPageCountReceived(4);

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(l10n_util::GetStringUTF8(
                IDS_GLIC_BUTTON_ENTRYPOINT_ASK_ABOUT_THIS_PAGE_LABEL),
            future.Get().value().cue_label);
  EXPECT_FALSE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTest, BasicAndPdfPageCountCondition) {
  content::WebContentsTester::For(web_contents_.get())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("pdf label");
  auto* pdf_condition = config->add_conditions();
  pdf_condition->set_signal(optimization_guide::proto::
                                CONTEXTUAL_CUEING_CLIENT_SIGNAL_PDF_PAGE_COUNT);
  pdf_condition->set_cueing_operator(
      optimization_guide::proto::ContextualCueingOperator::
          CONTEXTUAL_CUEING_OPERATOR_GREATER_THAN_OR_EQUAL_TO);
  pdf_condition->set_int64_threshold(2);

  // Second basic condition should get picked.
  config = metadata.add_cueing_configurations();
  config->set_cue_label("basic label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(l10n_util::GetStringUTF8(
                IDS_GLIC_BUTTON_ENTRYPOINT_ASK_ABOUT_THIS_PAGE_LABEL),
            future.Get().value().cue_label);
  EXPECT_FALSE(future.Get().value().is_dynamic);
}
#endif

class ContextualCueingPageDataTestDynamicCue
    : public ContextualCueingPageDataTest {
 public:
  void SetUp() override {
    ContextualCueingPageDataTest::SetUp();
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kContextualCueing, {{"UseDynamicCues", "true"}});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ContextualCueingPageDataTestDynamicCue, Basic) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("should not use this label");
  config->set_dynamic_cue_label("dynamic label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ("dynamic label", future.Get().value().cue_label);
  EXPECT_TRUE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTestDynamicCue, DynamicCueNotAvailable) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("basic label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(l10n_util::GetStringUTF8(
                IDS_GLIC_BUTTON_ENTRYPOINT_ASK_ABOUT_THIS_PAGE_LABEL),
            future.Get().value().cue_label);
  EXPECT_FALSE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTestDynamicCue, UseDynamicCueWithoutStaticCue) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_dynamic_cue_label("dynamic label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ("dynamic label", future.Get().value().cue_label);
  EXPECT_TRUE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTestDynamicCue, ReturnsDefaultText) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("should not use this label");
  config->set_dynamic_cue_label("dynamic label");
  config->set_default_text("prompt suggestion");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ("dynamic label", future.Get().value().cue_label);
  EXPECT_EQ("prompt suggestion", future.Get().value().prompt_suggestion);
  EXPECT_TRUE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTestDynamicCue,
       ReturnsAnchoredMessageTextFromDynamicCue) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("should not use this label");
  config->set_dynamic_cue_label("dynamic label");
  config->set_dynamic_cue_secondary_label("anchored message");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ("dynamic label", future.Get().value().cue_label);
  EXPECT_EQ("anchored message", future.Get().value().anchored_message_text);
  EXPECT_TRUE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTestDynamicCue,
       AnchoredMessageTextEmptyWhenNotSet) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("should not use this label");
  config->set_dynamic_cue_label("dynamic label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ("dynamic label", future.Get().value().cue_label);
  EXPECT_TRUE(future.Get().value().anchored_message_text.empty());
  EXPECT_TRUE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTest, StaticCueHasNoAnchoredMessageText) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("basic label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().value().anchored_message_text.empty());
  EXPECT_FALSE(future.Get().value().is_dynamic);
}

TEST_F(ContextualCueingPageDataTest, AllowedMimeTypesEmpty_MatchesAnyType) {
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("basic label");
  // No allowed_mime_types set, so it should match any page.

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(ContextualCueingPageDataTest, AllowedMimeTypesMatch_Succeeds) {
  content::WebContentsTester::For(web_contents_.get())
      ->SetMainFrameMimeType("text/html");

  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("html label");
  config->add_allowed_mime_types("text/html");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(ContextualCueingPageDataTest, AllowedMimeTypesNoMatch_Skipped) {
  content::WebContentsTester::For(web_contents_.get())
      ->SetMainFrameMimeType("text/html");

  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("pdf only label");
  config->add_allowed_mime_types("application/pdf");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get().error(), glic::NudgeDecision::kClientConditionsUnmet);
}

TEST_F(ContextualCueingPageDataTest, AllowedMimeTypesFallbackToSecondConfig) {
  content::WebContentsTester::For(web_contents_.get())
      ->SetMainFrameMimeType("text/html");

  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>>
      future;
  optimization_guide::proto::GlicContextualCueingMetadata metadata;

  // First config: only for PDF pages.
  auto* pdf_config = metadata.add_cueing_configurations();
  pdf_config->set_cue_label("pdf label");
  pdf_config->add_allowed_mime_types("application/pdf");

  // Second config: for any page (no mime type restriction).
  auto* any_config = metadata.add_cueing_configurations();
  any_config->set_cue_label("any label");

  ContextualCueingPageData::CreateForPage(web_contents_->GetPrimaryPage(),
                                          std::move(metadata),
                                          future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(l10n_util::GetStringUTF8(
                IDS_GLIC_BUTTON_ENTRYPOINT_ASK_ABOUT_THIS_PAGE_LABEL),
            future.Get().value().cue_label);
}

namespace {

base::expected<CueingResult, glic::NudgeDecision> EvaluateNullWordCount(
    content::Page& page,
    bool* requested_out) {
  optimization_guide::proto::GlicContextualCueingMetadata metadata;
  auto* config = metadata.add_cueing_configurations();
  config->set_cue_label("word count label");
  auto* cond = config->add_conditions();
  cond->set_signal(
      optimization_guide::proto::
          CONTEXTUAL_CUEING_CLIENT_SIGNAL_CONTENT_LENGTH_WORD_COUNT);
  cond->set_cueing_operator(
      optimization_guide::proto::
          CONTEXTUAL_CUEING_OPERATOR_LESS_THAN_OR_EQUAL_TO);
  cond->set_int64_threshold(10);
  base::test::TestFuture<base::expected<CueingResult, glic::NudgeDecision>> f;
  ContextualCueingPageData::CreateForPage(
      page, std::move(metadata), f.GetCallback(),
      base::BindOnce(
          [](bool* out, content::Page&,
             ContextualCueingPageData::PageContentCallback cb) {
            *out = true;
            std::move(cb).Run(nullptr);
          },
          requested_out));
  return f.Get();
}

}  // namespace

TEST_F(ContextualCueingPageDataTest,
       RequestsPageContentWhenNullContentFailsCondition) {
  bool requested = false;

  auto result =
      EvaluateNullWordCount(web_contents_->GetPrimaryPage(), &requested);

  EXPECT_TRUE(requested);
  EXPECT_EQ(result.error(), glic::NudgeDecision::kClientConditionsUnmet);
}

class ContextualCueingPageDataPrerenderTest
    : public ContextualCueingPageDataTest {
 public:
  ContextualCueingPageDataPrerenderTest() {
    feature_list_.InitAndDisableFeature(
        blink::features::kPrerender2MemoryControls);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ContextualCueingPageDataPrerenderTest,
       NonPrimaryPageContentCallbackReturnsInterrupted) {
  content::test::ScopedPrerenderWebContentsDelegate prerender_delegate(
      *web_contents_);
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://example.com/a"));
  content::RenderFrameHost* non_primary_rfh =
      content::WebContentsTester::For(web_contents_.get())
          ->AddPrerenderAndCommitNavigation(GURL("https://example.com/b"));
  bool requested = false;

  auto result = EvaluateNullWordCount(non_primary_rfh->GetPage(), &requested);

  EXPECT_TRUE(requested);
  EXPECT_EQ(result.error(), glic::NudgeDecision::kNudgeDecisionInterrupted);
}

}  // namespace glic
