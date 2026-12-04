// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/reader_mode/reader_mode_eligibility_tab_helper.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/optimization_guide/core/hints/mock_optimization_guide_decider.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/optimization_guide/core/hints/optimization_metadata.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/web_distiller/content/browser/distillable_page_utils.h"
#include "components/web_distiller/core/eligibility/reader_mode_eligibility.h"
#include "components/web_distiller/core/web_distiller_features.h"
#include "components/web_distiller/core/web_distiller_switches.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/fake_local_frame.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

constexpr base::TimeDelta kStartDelay = base::Seconds(1);
constexpr char kArticleUrl[] = "https://example.com/article";
constexpr char kIneligibleUrl[] = "https://www.google.com/search?q=a";
constexpr char kResultHistogram[] = "DomDistiller.Android.Eligibility.Result";
constexpr char kLatencyHistogram[] = "DomDistiller.Android.Eligibility.Latency";

class FakeEligibilityLocalFrame : public content::FakeLocalFrame {
 public:
  explicit FakeEligibilityLocalFrame(base::Value result)
      : result_(std::move(result)) {}

  void Bind(content::RenderFrameHost* rfh) {
    content::RenderFrameHostTester::For(rfh)->ResetLocalFrame();
    Init(rfh->GetRemoteAssociatedInterfaces());
  }

  void JavaScriptExecuteRequestInIsolatedWorld(
      const std::u16string& javascript,
      bool wants_result,
      int32_t world_id,
      JavaScriptExecuteRequestInIsolatedWorldCallback callback) override {
    std::move(callback).Run(result_.Clone());
  }

 private:
  base::Value result_;
};

struct EnabledEligibilityFeatureBase {
  EnabledEligibilityFeatureBase() {
    feature_list.InitAndEnableFeatureWithParameters(
        web_distiller::kReaderModeEligibilityDecider,
        {{"start_delay_ms", "1000"}});
  }

  base::test::ScopedFeatureList feature_list;
};

class ReaderModeEligibilityTabHelperTest
    : private EnabledEligibilityFeatureBase,
      public ChromeRenderViewHostTestHarness {
 public:
  ReaderModeEligibilityTabHelperTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void TearDown() override {
    tab_helper_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
    local_frame_.reset();
  }

 protected:
  void CreateTabHelper(
      optimization_guide::OptimizationGuideDecider* optimization_guide) {
    tab_helper_ = std::make_unique<ReaderModeEligibilityTabHelper>(
        web_contents(), optimization_guide);
  }

  // Commits `url`. Unless `keep_loading`, the page finishes loading and fires
  // DOMContentLoaded.
  void CommitPage(const GURL& url,
                  const std::string& mime_type = "text/html",
                  bool keep_loading = false) {
    std::unique_ptr<content::NavigationSimulator> navigation =
        content::NavigationSimulator::CreateBrowserInitiated(url,
                                                             web_contents());
    navigation->SetContentsMimeType(mime_type);
    navigation->SetKeepLoading(keep_loading);
    navigation->Commit();
  }

  // Commits `kArticleUrl` with `local_frame_` bound on the committing
  // RenderFrameHost before `Commit()` caches `local_frame_`.
  void CommitArticlePageWithScriptResult(base::Value script_result) {
    local_frame_ =
        std::make_unique<FakeEligibilityLocalFrame>(std::move(script_result));
    std::unique_ptr<content::NavigationSimulator> navigation =
        content::NavigationSimulator::CreateBrowserInitiated(GURL(kArticleUrl),
                                                             web_contents());
    navigation->SetContentsMimeType("text/html");
    navigation->ReadyToCommit();
    local_frame_->Bind(navigation->GetFinalRenderFrameHost());
    navigation->Commit();
  }

  // Binds `local_frame_` on the already committed main frame, so scripts run
  // there return `script_result`.
  void BindScriptResultOnMainFrame(base::Value script_result) {
    local_frame_ =
        std::make_unique<FakeEligibilityLocalFrame>(std::move(script_result));
    local_frame_->Bind(main_rfh());
  }

  std::optional<web_distiller::DistillabilityResult> GetLatestResult() {
    return web_distiller::GetLatestResult(web_contents());
  }

  base::HistogramTester histogram_tester_;
  // Declared before `tab_helper_` so it outlives the raw_ptr in `decider_`.
  testing::NiceMock<optimization_guide::MockOptimizationGuideDecider>
      optimization_guide_;
  std::unique_ptr<ReaderModeEligibilityTabHelper> tab_helper_;

 private:
  std::unique_ptr<FakeEligibilityLocalFrame> local_frame_;
};

TEST_F(ReaderModeEligibilityTabHelperTest, RegistersReaderModeEligible) {
  EXPECT_CALL(optimization_guide_,
              RegisterOptimizationTypes(testing::ElementsAre(
                  optimization_guide::proto::READER_MODE_ELIGIBLE)));

  CreateTabHelper(&optimization_guide_);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       EligibleScriptAndOptimizationGuideReportsDistillable) {
  EXPECT_CALL(
      optimization_guide_,
      CanApplyOptimization(
          GURL(kArticleUrl), optimization_guide::proto::READER_MODE_ELIGIBLE,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          optimization_guide::OptimizationMetadata()));

  CreateTabHelper(&optimization_guide_);
  CommitArticlePageWithScriptResult(base::Value(true));

  task_environment()->FastForwardBy(kStartDelay);

  std::optional<web_distiller::DistillabilityResult> result = GetLatestResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->is_distillable);
  EXPECT_TRUE(result->is_last);
  EXPECT_FALSE(result->is_mobile_friendly);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram,
      web_distiller::ReaderModeEligibility::kReaderModeEligible, 1);
  histogram_tester_.ExpectUniqueTimeSample(kLatencyHistogram, kStartDelay, 1);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       OptimizationGuideUnknownReportsNotDistillable) {
  EXPECT_CALL(
      optimization_guide_,
      CanApplyOptimization(
          GURL(kArticleUrl), optimization_guide::proto::READER_MODE_ELIGIBLE,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kUnknown,
          optimization_guide::OptimizationMetadata()));

  CreateTabHelper(&optimization_guide_);
  CommitArticlePageWithScriptResult(base::Value(true));

  task_environment()->FastForwardBy(kStartDelay);

  std::optional<web_distiller::DistillabilityResult> result = GetLatestResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->is_distillable);
  EXPECT_TRUE(result->is_last);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram,
      web_distiller::ReaderModeEligibility::
          kReaderModeNotEligibleOptimizationGuideUnknown,
      1);
  histogram_tester_.ExpectUniqueTimeSample(kLatencyHistogram, kStartDelay, 1);
}

TEST_F(ReaderModeEligibilityTabHelperTest, IneligibleUrlReportsNotDistillable) {
  CreateTabHelper(/*optimization_guide=*/nullptr);
  CommitPage(GURL(kIneligibleUrl));

  task_environment()->FastForwardBy(kStartDelay - base::Milliseconds(1));
  EXPECT_FALSE(GetLatestResult().has_value());

  task_environment()->FastForwardBy(base::Milliseconds(1));
  std::optional<web_distiller::DistillabilityResult> result = GetLatestResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->is_distillable);
  EXPECT_TRUE(result->is_last);
  EXPECT_FALSE(result->is_mobile_friendly);
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(ReaderModeEligibilityTabHelperTest, NonHtmlReportsNotDistillable) {
  CreateTabHelper(/*optimization_guide=*/nullptr);
  CommitPage(GURL("https://example.com/image.png"), "image/png");

  task_environment()->FastForwardBy(kStartDelay);

  std::optional<web_distiller::DistillabilityResult> result = GetLatestResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->is_distillable);
}

TEST_F(ReaderModeEligibilityTabHelperTest, PrimaryPageChangeCancelsDecision) {
  CreateTabHelper(/*optimization_guide=*/nullptr);
  CommitPage(GURL(kIneligibleUrl));

  // The next page commits but hasn't fired DOMContentLoaded yet.
  CommitPage(GURL("https://www.google.com/search?q=b"), "text/html",
             /*keep_loading=*/true);
  task_environment()->FastForwardBy(kStartDelay);

  EXPECT_FALSE(GetLatestResult().has_value());
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       SameDocumentNavigationKeepsDecision) {
  CreateTabHelper(/*optimization_guide=*/nullptr);
  CommitPage(GURL(kIneligibleUrl));
  task_environment()->FastForwardBy(kStartDelay / 2);

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=a#section"), main_rfh())
      ->CommitSameDocument();
  task_environment()->FastForwardBy(kStartDelay / 2);

  // The result arrives on the original schedule, so the decision wasn't
  // restarted.
  EXPECT_TRUE(GetLatestResult().has_value());
}

TEST_F(ReaderModeEligibilityTabHelperTest, SubframeDOMContentLoadedIgnored) {
  CreateTabHelper(/*optimization_guide=*/nullptr);
  CommitPage(GURL(kIneligibleUrl), "text/html", /*keep_loading=*/true);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");

  tab_helper_->DOMContentLoaded(subframe);
  task_environment()->FastForwardBy(kStartDelay);

  EXPECT_FALSE(GetLatestResult().has_value());
}

// Tests that a primary page change cancels the pending decision without
// re-running it, even when the page has already fired DOMContentLoaded (e.g. a
// back/forward cache restore), while DOMContentLoaded starts a decision once.
TEST_F(ReaderModeEligibilityTabHelperTest,
       PrimaryPageChangeOnLoadedPageDoesNotRestartDecision) {
  CreateTabHelper(/*optimization_guide=*/nullptr);
  CommitPage(GURL(kIneligibleUrl));
  ASSERT_TRUE(main_rfh()->IsDOMContentLoaded());

  tab_helper_->PrimaryPageChanged(main_rfh()->GetPage());
  task_environment()->FastForwardBy(kStartDelay);
  EXPECT_FALSE(GetLatestResult().has_value());

  tab_helper_->DOMContentLoaded(main_rfh());
  task_environment()->FastForwardBy(kStartDelay);

  std::optional<web_distiller::DistillabilityResult> result = GetLatestResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->is_distillable);
  EXPECT_TRUE(result->is_last);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       HeuristicsAlwaysTrueForcesHttpDistillableImmediately) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kDistillerHeuristics,
      switches::distiller_heuristics::kAlwaysTrue);
  CreateTabHelper(/*optimization_guide=*/nullptr);

  CommitPage(GURL(kIneligibleUrl));

  // Reported immediately without waiting for `kStartDelay` or recording
  // eligibility histograms.
  std::optional<web_distiller::DistillabilityResult> result = GetLatestResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->is_distillable);
  EXPECT_TRUE(result->is_last);
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       HeuristicsAlwaysTrueIgnoresNonHttpUrl) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kDistillerHeuristics,
      switches::distiller_heuristics::kAlwaysTrue);
  CreateTabHelper(/*optimization_guide=*/nullptr);

  CommitPage(GURL("about:blank"));

  EXPECT_FALSE(GetLatestResult().has_value());
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       NonHttpUrlDoesNotReportDistillability) {
  CreateTabHelper(/*optimization_guide=*/nullptr);

  CommitPage(GURL("chrome-distiller://abc/"));
  task_environment()->FastForwardBy(kStartDelay);

  EXPECT_FALSE(GetLatestResult().has_value());
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       ErrorDocumentDoesNotRunDeciderOrReportDistillability) {
  CreateTabHelper(/*optimization_guide=*/nullptr);
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateBrowserInitiated(GURL(kArticleUrl),
                                                           web_contents());
  navigation->Fail(net::ERR_INTERNET_DISCONNECTED);
  navigation->CommitErrorPage();
  ASSERT_TRUE(main_rfh()->IsErrorDocument());
  // Answer the eligibility script with "eligible", so a missing error page
  // check reports the page as distillable.
  BindScriptResultOnMainFrame(base::Value(true));

  tab_helper_->DOMContentLoaded(main_rfh());
  task_environment()->FastForwardBy(kStartDelay);

  EXPECT_FALSE(GetLatestResult().has_value());
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       HeuristicsNoneDoesNotReportDistillability) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kDistillerHeuristics, switches::distiller_heuristics::kNone);
  CreateTabHelper(/*optimization_guide=*/nullptr);

  // Answer the eligibility script with "eligible", so falling through to the
  // decider reports the page as distillable.
  CommitArticlePageWithScriptResult(base::Value(true));
  task_environment()->FastForwardBy(kStartDelay);

  EXPECT_FALSE(GetLatestResult().has_value());
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       HeuristicsOtherValuesFallThroughToDecider) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kDistillerHeuristics,
      switches::distiller_heuristics::kAdaBoost);
  CreateTabHelper(/*optimization_guide=*/nullptr);

  CommitArticlePageWithScriptResult(base::Value(true));
  EXPECT_FALSE(GetLatestResult().has_value());

  task_environment()->FastForwardBy(kStartDelay);

  std::optional<web_distiller::DistillabilityResult> result = GetLatestResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->is_distillable);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram,
      web_distiller::ReaderModeEligibility::kReaderModeEligible, 1);
}

TEST_F(ReaderModeEligibilityTabHelperTest,
       RendererDistillabilityServiceDisabledWhenFeatureEnabled) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(profile());
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitchASCII(switches::kProcessType,
                                 switches::kRendererProcess);

  client.AppendExtraCommandLineSwitches(&command_line,
                                        process_host.GetID().value());

  EXPECT_FALSE(command_line.HasSwitch(switches::kEnableDistillabilityService));
}

struct DisabledEligibilityFeatureBase {
  DisabledEligibilityFeatureBase() {
    feature_list.InitAndDisableFeature(
        web_distiller::kReaderModeEligibilityDecider);
  }

  base::test::ScopedFeatureList feature_list;
};

class ReaderModeEligibilityTabHelperDisabledTest
    : private DisabledEligibilityFeatureBase,
      public ChromeRenderViewHostTestHarness {};

TEST_F(ReaderModeEligibilityTabHelperDisabledTest,
       RendererDistillabilityServiceEnabledWhenFeatureDisabled) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(profile());
  base::CommandLine default_command_line(base::CommandLine::NO_PROGRAM);
  default_command_line.AppendSwitchASCII(switches::kProcessType,
                                         switches::kRendererProcess);

  client.AppendExtraCommandLineSwitches(&default_command_line,
                                        process_host.GetID().value());

  EXPECT_TRUE(
      default_command_line.HasSwitch(switches::kEnableDistillabilityService));
}

}  // namespace
