// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/core/distiller_page.h"

#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "components/web_distiller/core/distiller_options.h"
#include "components/web_distiller/core/extraction_utils.h"
#include "components/web_distiller/core/proto/distilled_page.pb.h"
#include "components/web_distiller/core/web_distiller_constants.h"
#include "components/web_distiller/core/web_distiller_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace web_distiller {

namespace {

// This is a minimal concrete class that inherits from DistillerPage. It
// overrides the implementation of distillation to immediately call the
// completion handler, simulating a success or failure result for the test.
class TestDistillerPage : public DistillerPage {
 public:
  // This enum controls which distillation outcome the mock will simulate.
  enum class SimulatedResult {
    kSuccess,
    kParseFailure,
    kNoResult,
    kCustomResult,
    kNullResult,
  };

  TestDistillerPage() { SetMinimumAllowableDistilledContentLength(0); }

  // Configures the mock to simulate a specific result.
  void SetNextResult(SimulatedResult result) { simulate_result_ = result; }

  // Configures the mock to simulate a specific result value.
  void SetNextResultValue(std::optional<base::Value> val) {
    simulate_result_ = SimulatedResult::kCustomResult;
    simulate_result_val_ = std::move(val);
  }

  // The overridden implementation now simulates one of three outcomes based on
  // the configuration set by SetNextResult().
  void DistillPageImpl(const GURL& url, const std::string& script) override {
    switch (simulate_result_) {
      case SimulatedResult::kSuccess: {
        // A valid (but empty) dictionary simulates a parsable result from the
        // distiller, leading to `kSuccess`.
        const base::Value success_value(base::Value::Type::DICT);
        OnDistillationDone(url, &success_value);
        break;
      }
      case SimulatedResult::kParseFailure: {
        // An invalid type (e.g., a string instead of a dict) will cause a
        // parse failure, leading to `kParseFailure`.
        const base::Value parse_failure_value("not a dictionary");
        OnDistillationDone(url, &parse_failure_value);
        break;
      }
      case SimulatedResult::kNoResult: {
        // A NONE value simulates the distiller returning nothing, which leads
        // to `kNoResult`.
        const base::Value no_result_value(base::Value::Type::NONE);
        OnDistillationDone(url, &no_result_value);
        break;
      }
      case SimulatedResult::kCustomResult: {
        OnDistillationDone(url, &simulate_result_val_.value());
        break;
      }
      case SimulatedResult::kNullResult: {
        OnDistillationDone(url, nullptr);
        break;
      }
    }
  }

 private:
  SimulatedResult simulate_result_ = SimulatedResult::kSuccess;
  std::optional<base::Value> simulate_result_val_ = std::nullopt;
};

class DistillerPageTest : public testing::Test {
 protected:
  DistillerPageTest() = default;
  ~DistillerPageTest() override = default;

  base::test::TaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
};

// Test that the kSuccess value is recorded when distillation is successful.
TEST_F(DistillerPageTest, RecordsSuccessMetric) {
  TestDistillerPage distiller_page;
  distiller_page.SetNextResult(TestDistillerPage::SimulatedResult::kSuccess);

  distiller_page.DistillPage(GURL("http://example.com/success"),
                             DistillerOptions(), base::DoNothing());

  // Check that the UMA metric was recorded with the correct enum value.
  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kSuccess, 1);
}

// Test that the kParseFailure value is recorded when the result is unparsable.
TEST_F(DistillerPageTest, RecordsParseFailureMetric) {
  TestDistillerPage distiller_page;
  distiller_page.SetNextResult(
      TestDistillerPage::SimulatedResult::kParseFailure);

  distiller_page.DistillPage(GURL("http://example.com/failure"),
                             DistillerOptions(), base::DoNothing());

  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kParseFailure,
                                       1);
}

// Test that the kNoResult value is recorded when the distiller returns nothing.
TEST_F(DistillerPageTest, RecordsNoResultMetric) {
  TestDistillerPage distiller_page;
  distiller_page.SetNextResult(TestDistillerPage::SimulatedResult::kNoResult);

  distiller_page.DistillPage(GURL("http://example.com/no-result"),
                             DistillerOptions(), base::DoNothing());

  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kNoData, 1);
}

// Test that the kNullResult value is recorded when the distiller returns null.
TEST_F(DistillerPageTest, RecordsNullResultMetric) {
  TestDistillerPage distiller_page;
  distiller_page.SetNextResult(TestDistillerPage::SimulatedResult::kNullResult);

  distiller_page.DistillPage(GURL("http://example.com/null-result"),
                             DistillerOptions(), base::DoNothing());

  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kNoData, 1);
}

// Asserts the fields exist in the DistilledPageProto.
void AssertCorrectDistilledPageProto(const DistilledPageProto& result,
                                     const std::string& title,
                                     const std::string& content,
                                     const std::string& text_content,
                                     const std::string& dir,
                                     const int word_count) {
  ASSERT_EQ(title, result.title());
  ASSERT_EQ(content, result.html());
  ASSERT_EQ(text_content, result.text_content());
  ASSERT_EQ(dir, result.text_direction());
  ASSERT_EQ(word_count, result.word_count());
}

TEST_F(DistillerPageTest, DistillerObjectIsExtracted) {
  base::DictValue distiller_result;
  const std::string title = "test_title";
  distiller_result.Set(kDistilledTitleKey, title);
  const std::string content = "test content";
  distiller_result.Set(kDistilledContentKey, content);
  const std::string dir = "ltr";
  distiller_result.Set(kDistilledTextDirectionKey, dir);
  const std::string text_content =
      "one two; three. four!  fivefive six, seven, eight nine ten";
  distiller_result.Set(kDistilledTextContentKey, text_content);
  TestDistillerPage distiller_page;
  distiller_page.SetNextResultValue(base::Value(std::move(distiller_result)));

  base::RunLoop run_loop;
  DistillerPage::DistillerPageCallback cb =
      base::BindOnce(
          [](std::string title, std::string content, std::string text_content,
             std::string dir, int word_count,
             std::unique_ptr<DistilledPageProto> distilled_page,
             DistillationParseResult result) {
            EXPECT_EQ(DistillationParseResult::kSuccess, result);
            AssertCorrectDistilledPageProto(*distilled_page, title, content,
                                            text_content, dir, 10);
          },
          title, content, text_content, dir, 10)
          .Then(run_loop.QuitClosure());
  distiller_page.DistillPage(GURL("http://example.com/success"),
                             DistillerOptions(), std::move(cb));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kSuccess, 1);
}

TEST_F(DistillerPageTest, DistillerObjectIsExtracted_AutoDirWhenNoneProvided) {
  base::DictValue distiller_result;
  const std::string title = "test_title";
  distiller_result.Set(kDistilledTitleKey, title);
  const std::string content = "test content";
  distiller_result.Set(kDistilledContentKey, content);
  const std::string dir = "auto";
  const std::string text_content =
      "one two; three. four!  fivefive six, seven, eight nine ten";
  distiller_result.Set(kDistilledTextContentKey, text_content);
  TestDistillerPage distiller_page;
  distiller_page.SetNextResultValue(base::Value(std::move(distiller_result)));

  base::RunLoop run_loop;
  DistillerPage::DistillerPageCallback cb =
      base::BindOnce(
          [](std::string title, std::string content, std::string text_content,
             std::string dir, int word_count,
             std::unique_ptr<DistilledPageProto> distilled_page,
             DistillationParseResult result) {
            EXPECT_EQ(DistillationParseResult::kSuccess, result);
            AssertCorrectDistilledPageProto(*distilled_page, title, content,
                                            text_content, dir, 10);
          },
          title, content, text_content, dir, 10)
          .Then(run_loop.QuitClosure());
  distiller_page.DistillPage(GURL("http://example.com/success"),
                             DistillerOptions(), std::move(cb));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kSuccess, 1);
}

TEST_F(DistillerPageTest, DistillerObjectIsExtracted_FailureWhenNotDict) {
  base::Value distiller_result("undefined");
  TestDistillerPage distiller_page;
  distiller_page.SetNextResultValue(base::Value(std::move(distiller_result)));

  base::RunLoop run_loop;
  DistillerPage::DistillerPageCallback cb =
      base::BindOnce([](std::unique_ptr<DistilledPageProto> distilled_page,
                        DistillationParseResult result) {
        EXPECT_EQ(DistillationParseResult::kParseFailure, result);
      }).Then(run_loop.QuitClosure());
  distiller_page.DistillPage(GURL("http://example.com/success"),
                             DistillerOptions(), std::move(cb));
  run_loop.Run();

  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kParseFailure,
                                       1);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(DistillerPageTest, DistillationFailsWhenMinContentLengthNotMet) {
  base::DictValue distiller_result;
  const std::string title = "test_title";
  distiller_result.Set(kDistilledTitleKey, title);
  const std::string content = "test content";
  distiller_result.Set(kDistilledContentKey, content);
  const std::string dir = "ltr";
  distiller_result.Set(kDistilledTextDirectionKey, dir);
  const std::string text_content =
      "one two; three. four!  fivefive six, seven, eight nine ten";
  distiller_result.Set(kDistilledTextContentKey, text_content);
  TestDistillerPage distiller_page;
  distiller_page.SetMinimumAllowableDistilledContentLength(1000);
  distiller_page.SetNextResultValue(base::Value(std::move(distiller_result)));

  base::RunLoop run_loop;
  DistillerPage::DistillerPageCallback cb =
      base::BindOnce(
          [](std::string title, std::string content, std::string dir,
             int word_count, std::unique_ptr<DistilledPageProto> distilled_page,
             DistillationParseResult result) {
            EXPECT_EQ(DistillationParseResult::kContentTooShort, result);
          },
          title, content, dir, 10)
          .Then(run_loop.QuitClosure());
  distiller_page.DistillPage(GURL("http://example.com/success"),
                             DistillerOptions(), std::move(cb));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample(
      "DomDistiller.Distillation.Result",
      DistillationParseResult::kContentTooShort, 1);
}

TEST_F(DistillerPageTest,
       DistillationSucceedsWhenCustomLowerMinContentLengthMet) {
  base::DictValue distiller_result;
  const std::string title = "test_title";
  distiller_result.Set(kDistilledTitleKey, title);
  const std::string content = "test content";
  distiller_result.Set(kDistilledContentKey, content);
  const std::string dir = "ltr";
  distiller_result.Set(kDistilledTextDirectionKey, dir);
  const std::string text_content =
      "one two; three. four!  fivefive six, seven, eight nine ten";
  distiller_result.Set(kDistilledTextContentKey, text_content);

  // Use a threshold (10 words) lower than the 100-word Android default and
  // verify that a 10-word article succeeds.
  TestDistillerPage distiller_page;
  distiller_page.SetMinimumAllowableDistilledContentLength(10);
  distiller_page.SetNextResultValue(base::Value(std::move(distiller_result)));

  base::RunLoop run_loop;
  DistillerPage::DistillerPageCallback cb =
      base::BindOnce(
          [](std::string title, std::string content, std::string text_content,
             std::string dir, int word_count,
             std::unique_ptr<DistilledPageProto> distilled_page,
             DistillationParseResult result) {
            EXPECT_EQ(DistillationParseResult::kSuccess, result);
            AssertCorrectDistilledPageProto(*distilled_page, title, content,
                                            text_content, dir, word_count);
          },
          title, content, text_content, dir, 10)
          .Then(run_loop.QuitClosure());
  distiller_page.DistillPage(GURL("http://example.com/success"),
                             DistillerOptions(), std::move(cb));
  run_loop.Run();
  histogram_tester_.ExpectUniqueSample("DomDistiller.Distillation.Result",
                                       DistillationParseResult::kSuccess, 1);
}
#endif

// Test that the distiller script options are injected correctly.
TEST_F(DistillerPageTest, DistillerScriptOptionsHandling) {
  DistillerOptions custom_options;
  std::string default_script = GetDistillerScript(custom_options);
  EXPECT_NE(std::string::npos, default_script.find("})(undefined, true);"));

  custom_options.allowed_video_regex = "youtube|vimeo";
  std::string custom_script = GetDistillerScript(custom_options);
  EXPECT_NE(std::string::npos,
            custom_script.find("})(\"youtube|vimeo\", true);"));

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kWebDistillerIgnoreCssHiddenElements);
  std::string disabled_script = GetDistillerScript(custom_options);
  EXPECT_NE(std::string::npos,
            disabled_script.find("})(\"youtube|vimeo\", false);"));
}

}  // namespace

}  // namespace web_distiller
