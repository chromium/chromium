// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/ai/ai_on_device_session.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/subresource_filter/subresource_filter_browser_test_harness.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/manifest_component_directory.h"
#include "components/optimization_guide/core/model_execution/model_execution_features.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/performance_class.h"
#include "components/optimization_guide/core/model_execution/test/fake_model_assets.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/features/summarize.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/proto/string_value.pb.h"
#include "components/page_load_metrics/browser/page_load_metrics_test_waiter.h"
#include "components/subresource_filter/core/common/test_ruleset_utils.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/on_device_model/public/cpp/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "url/gurl.h"

namespace {

optimization_guide::proto::SolutionConfig CreateSummarizerSolutionConfig() {
  optimization_guide::proto::OnDeviceModelExecutionFeatureConfig config;
  config.set_feature(
      optimization_guide::proto::MODEL_EXECUTION_FEATURE_SUMMARIZE);

  auto* input_config = config.mutable_input_config();
  input_config->set_request_base_name(
      optimization_guide::proto::SummarizeRequest().GetTypeName());
  input_config->set_max_execute_tokens(8096);

  *input_config->add_execute_substitutions() =
      optimization_guide::FieldSubstitution(
          "%s", optimization_guide::ProtoField(
                    {optimization_guide::proto::SummarizeRequest::
                         kSharedContextFieldNumber}));
  *input_config
       ->add_execute_substitutions() = optimization_guide::FieldSubstitution(
      "%s",
      optimization_guide::ProtoField(
          {optimization_guide::proto::SummarizeRequest::kArticleFieldNumber}));
  *input_config
       ->add_execute_substitutions() = optimization_guide::FieldSubstitution(
      "%s",
      optimization_guide::ProtoField(
          {optimization_guide::proto::SummarizeRequest::kContextFieldNumber}));

  auto* output_config = config.mutable_output_config();
  output_config->set_proto_type(
      optimization_guide::proto::StringValue().GetTypeName());
  *output_config->mutable_proto_field() =
      optimization_guide::StringValueField();

  optimization_guide::proto::SolutionConfig solution;
  *solution.mutable_feature() = config;
  return solution;
}

class SummarizerOnDeviceAssets {
 public:
  SummarizerOnDeviceAssets()
      : base_model_asset_(optimization_guide::FakeBaseModelAsset::Content{}),
        manifest_component_dir_(BuildManifest()),
        manifest_override_(optimization_guide::ManifestOverrideBuilder()
                               .SetManifestPath(manifest_component_dir_.path())
                               .AddComponentOverride("base_model_public_key",
                                                     "0.0.1",
                                                     base_model_asset_.path())
                               .Build()) {
    manifest_component_dir_.Add("summarizer_config.binarypb",
                                CreateSummarizerSolutionConfig());
  }

  const optimization_guide::ManifestOverrideFile& manifest_override() const {
    return manifest_override_;
  }

 private:
  static optimization_guide::proto::Manifest BuildManifest() {
    using optimization_guide::DeviceCategory;
    using optimization_guide::proto::BaseModelRecipe;
    optimization_guide::ManifestBuilder builder;
    builder.Add("base_model", optimization_guide::OnDemandComponent(
                                  "base_model_public_key", "0.0.1"));
    builder.Add(
        "base_model_recipe",
        optimization_guide::BaseModelRecipe(
            optimization_guide::FileReference("base_model", "weights.bin"),
            optimization_guide::BaseModelRecipeArgs(
                BaseModelRecipe::BACKEND_TYPE_CPU,
                BaseModelRecipe::PERFORMANCE_HINT_UNSPECIFIED, {}, 8096)));
    builder.Add(
        "summarizer_solution",
        optimization_guide::SolutionRecipe(
            "base_model_recipe", optimization_guide::FileReference(
                                     "manifest", "summarizer_config.binarypb")),
        {
            optimization_guide::DeviceUseCase{DeviceCategory::kCpu,
                                              "summarizer_api"},
            optimization_guide::DeviceUseCase{DeviceCategory::kGpuLowTier,
                                              "summarizer_api"},
            optimization_guide::DeviceUseCase{DeviceCategory::kGpuHighTier,
                                              "summarizer_api"},
        });

    optimization_guide::proto::SummarizerFeatureConfig summarizer_cfg;
    summarizer_cfg.set_default_use_case("summarizer_api");
    auto cfg_any = optimization_guide::AnyWrapProto(summarizer_cfg);
    builder.SetFeatureConfig(DeviceCategory::kCpu, "summarizer_api", cfg_any);
    builder.SetFeatureConfig(DeviceCategory::kGpuLowTier, "summarizer_api",
                             cfg_any);
    builder.SetFeatureConfig(DeviceCategory::kGpuHighTier, "summarizer_api",
                             cfg_any);

    return builder.Build();
  }

  optimization_guide::FakeBaseModelAsset base_model_asset_;
  optimization_guide::ManifestComponentDirectory manifest_component_dir_;
  optimization_guide::ManifestOverrideFile manifest_override_;
};

std::unique_ptr<net::test_server::HttpResponse> HandleTestRequest(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  if (request.relative_url == "/page.html") {
    response->set_content_type("text/html");
    response->set_content(R"(
      <!DOCTYPE html>
      <html>
        <head><script src="/ad_script.js"></script></head>
        <body>Hello</body>
      </html>
    )");
    return response;
  }
  if (request.relative_url == "/ad_script.js") {
    response->set_content_type("application/javascript");
    response->set_content(R"(
      window.runAdSummarize = async () => {
        const summarizer = await Summarizer.create();
        return await summarizer.summarize("Some article text to summarize.");
      };
    )");
    return response;
  }
  return nullptr;
}

class AISummarizerAdMetricsBrowserTest
    : public subresource_filter::SubresourceFilterBrowserTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatureStates({
        {blink::features::kAISummarizationAPI, true},
        // Use the fake ChromeML backend on branded builds so the real
        // internal library does not try to load FakeBaseModelAsset.
        {on_device_model::features::kUseFakeChromeML, true},
        {optimization_guide::features::kOptimizationGuideModelExecution, true},
        {optimization_guide::kOptimizationGuideManifestBroker, true},
        {optimization_guide::kLogOnDeviceMetricsOnStartup, false},
    });
    subresource_filter::SubresourceFilterBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* cmd) override {
    subresource_filter::SubresourceFilterBrowserTest::SetUpCommandLine(cmd);
    cmd->AppendSwitchPath("optimization-guide-manifest-override",
                          assets_.manifest_override().path());
  }

  void SetUpLocalStatePrefService(PrefService* local_state) override {
    subresource_filter::SubresourceFilterBrowserTest::
        SetUpLocalStatePrefService(local_state);
    optimization_guide::UsageTracker(local_state)
        .RaisePriority("summarizer_api",
                       optimization_guide::UsageTracker::Priority::kBestEffort);
    optimization_guide::UpdatePerformanceClassPref(
        local_state,
        optimization_guide::OnDeviceModelPerformanceClass::kVeryHigh);
  }

  void SetUpOnMainThread() override {
    if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
      GTEST_SKIP() << "On-device execution is not enabled on this platform.";
    }
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleTestRequest));
    subresource_filter::SubresourceFilterBrowserTest::SetUpOnMainThread();
  }

 protected:
  void RunSummarizerAndFlushMetrics(bool mark_script_as_ad) {
    base::AutoReset<base::TimeDelta> min_execution_time =
        AIOnDeviceSession::SetMinExecutionTimeForTesting(
            base::Milliseconds(500));

    // Wait for the manifest broker to mark kSummarize as eligible.
    auto* opt_guide =
        OptimizationGuideKeyedServiceFactory::GetForProfile(GetProfile());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return opt_guide->GetOnDeviceModelEligibility(
                 optimization_guide::mojom::OnDeviceFeature::kSummarize) ==
             optimization_guide::OnDeviceModelEligibilityReason::kSuccess;
    })) << "Eligibility: "
        << static_cast<int>(opt_guide->GetOnDeviceModelEligibility(
               optimization_guide::mojom::OnDeviceFeature::kSummarize));

    if (mark_script_as_ad) {
      SetRulesetWithRules(
          {subresource_filter::testing::CreateSuffixRule("ad_script.js")});
    } else {
      SetRulesetWithRules({});
    }

    page_load_metrics::PageLoadMetricsTestWaiter waiter(web_contents());
    waiter.AddMinimumAggregateCpuTimeExpectation(base::Milliseconds(500));

    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL("/page.html")));

    ASSERT_EQ(true, content::EvalJs(web_contents(), R"(
      (async () => {
        const result = await window.runAdSummarize();
        return typeof result === 'string' && result.length > 0;
      })()
    )"));

    waiter.Wait();

    // Navigate away to flush page load metrics and UKM.
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  SummarizerOnDeviceAssets assets_;
};

IN_PROC_BROWSER_TEST_F(AISummarizerAdMetricsBrowserTest,
                       AdScriptSummarizerInferenceUpdatesAdCpuMetrics) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  base::HistogramTester histogram_tester;
  RunSummarizerAndFlushMetrics(/*mark_script_as_ad=*/true);

  // Verify UMA histogram records >= 500ms of non-ad-frame ad script CPU time
  // (451 is the lower bound of the exponential bucket containing 500).
  auto samples = histogram_tester.GetAllSamples(
      "PageLoad.Clients.Ads.Cpu.NonAdFrames.Aggregate.AdScripts.TotalUsage");
  ASSERT_EQ(1u, samples.size());
  EXPECT_EQ(1, samples.front().count);
  EXPECT_GE(samples.front().min, 450);

  // Verify UKM AdPageLoad records AdCpuTime and NonAdFrameAdCpuTimeMs.
  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::AdPageLoad::kEntryName);
  ASSERT_EQ(1u, entries.size());
  const int64_t* ad_cpu_time = ukm_recorder.GetEntryMetric(
      entries.front(), ukm::builders::AdPageLoad::kAdCpuTimeName);
  ASSERT_TRUE(ad_cpu_time);
  EXPECT_GE(*ad_cpu_time, 500);

  const int64_t* non_ad_frame_ad_cpu_time = ukm_recorder.GetEntryMetric(
      entries.front(), ukm::builders::AdPageLoad::kNonAdFrameAdCpuTimeMsName);
  ASSERT_TRUE(non_ad_frame_ad_cpu_time);
  EXPECT_GE(*non_ad_frame_ad_cpu_time,
            ukm::GetExponentialBucketMinForFineUserTiming(500));
}

IN_PROC_BROWSER_TEST_F(
    AISummarizerAdMetricsBrowserTest,
    NonAdScriptSummarizerInferenceDoesNotUpdateAdCpuMetrics) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  base::HistogramTester histogram_tester;
  RunSummarizerAndFlushMetrics(/*mark_script_as_ad=*/false);

  histogram_tester.ExpectTotalCount(
      "PageLoad.Clients.Ads.Cpu.NonAdFrames.Aggregate.AdScripts.TotalUsage", 0);
  EXPECT_TRUE(
      ukm_recorder.GetEntriesByName(ukm::builders::AdPageLoad::kEntryName)
          .empty());
}

}  // namespace
