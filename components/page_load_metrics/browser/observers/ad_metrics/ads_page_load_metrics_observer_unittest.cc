// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/browser/observers/ad_metrics/ads_page_load_metrics_observer.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "components/blocklist/opt_out_blocklist/opt_out_blocklist_data.h"
#include "components/blocklist/opt_out_blocklist/opt_out_blocklist_delegate.h"
#include "components/blocklist/opt_out_blocklist/opt_out_store.h"
#include "components/heavy_ad_intervention/heavy_ad_blocklist.h"
#include "components/heavy_ad_intervention/heavy_ad_features.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/page_load_metrics/browser/features.h"
#include "components/page_load_metrics/browser/metrics_navigation_throttle.h"
#include "components/page_load_metrics/browser/metrics_web_contents_observer.h"
#include "components/page_load_metrics/browser/observers/ad_metrics/frame_tree_data.h"
#include "components/page_load_metrics/browser/observers/page_load_metrics_observer_tester.h"
#include "components/page_load_metrics/browser/page_load_metrics_observer.h"
#include "components/page_load_metrics/browser/page_load_tracker.h"
#include "components/page_load_metrics/common/page_load_metrics_util.h"
#include "components/page_load_metrics/common/test/page_load_metrics_test_util.h"
#include "components/subresource_filter/content/browser/content_subresource_filter_throttle_manager.h"
#include "components/subresource_filter/content/browser/subresource_filter_observer_manager.h"
#include "components/subresource_filter/content/browser/subresource_filter_test_harness.h"
#include "components/subresource_filter/core/common/load_policy.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/global_request_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/fake_local_frame.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/host_port_pair.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"
#include "url/gurl.h"

using content::NavigationSimulator;
using content::RenderFrameHost;
using content::RenderFrameHostTester;
using content::TestNavigationThrottle;

namespace page_load_metrics {

namespace {

struct ExpectedFrameBytes {
  ExpectedFrameBytes(base::ByteSize cached, base::ByteSize uncached)
      : cached(cached), uncached(uncached) {}
  base::ByteSize cached;
  base::ByteSize uncached;

  bool operator<(const ExpectedFrameBytes& other) const {
    return cached < other.cached ||
           (cached == other.cached && uncached < other.uncached);
  }
};

struct CreativeOriginTest {
  std::vector<std::string> urls;
  size_t creative_index;
  OriginStatus expected_origin_status;
};

struct CreativeOriginTestWithThrottling {
  std::string page_url;
  std::vector<std::string> subframe_urls;
  std::vector<bool> throttled;
  size_t creative_index;
  bool should_paint;
  OriginStatusWithThrottling expected_origin_status;
};

enum class ResourceCached { kNotCached = 0, kCachedHttp, kCachedMemory };
enum class FrameType { AD = 0, NON_AD };

constexpr base::TimeDelta kParseStartTime = base::Milliseconds(3);
constexpr base::TimeDelta kCreativeEligibleToPaintTime = base::Milliseconds(4);
constexpr base::TimeDelta kCreativeFCPTime = base::Milliseconds(5);
constexpr base::TimeDelta kOtherFrameEligibleToPaintTime =
    base::Milliseconds(9);
constexpr base::TimeDelta kOtherFrameFCPTime = base::Milliseconds(10);
constexpr char kAdUrl[] = "https://ads.com/ad/disallowed.html";
constexpr char kOtherAdUrl[] = "https://other-ads.com/ad/disallowed.html";
constexpr char kNonAdUrl[] = "https://foo.com/";
constexpr char kNonAdUrlSameOrigin[] = "https://ads.com/foo";
constexpr char kAllowedUrl[] = "https://foo.com/ad/not_disallowed.html";

constexpr char kAdClickHistoryQueryCountHistogramId[] =
    "PageLoad.Clients.Ads.AdClick.HistoryQueryCount2";
constexpr char kAdClickEtldPlusOneHistoryQueryCountHistogramId[] =
    "PageLoad.Clients.Ads.AdClick.EtldPlusOneHistoryQueryCount2";

constexpr base::ByteSize kMaxHeavyAdNetworkBytes =
    heavy_ad_thresholds::kMaxNetworkBytes +
    AdsPageLoadMetricsObserver::HeavyAdThresholdNoiseProvider::
        kMaxNetworkThresholdNoiseBytes;

// Calls PopulateRequiredTimingFields with |first_eligible_to_paint| and
// |first_contentful_paint| fields temporarily nullified.
void PopulateRequiredTimingFieldsExceptFEtPAndFCP(
    mojom::PageLoadTiming* inout_timing) {
  // Save FEtP and FCP values in temp variables and then reset the fields.
  auto first_eligible_to_paint =
      inout_timing->paint_timing->first_eligible_to_paint;
  inout_timing->paint_timing->first_eligible_to_paint.reset();

  auto first_contentful_paint =
      inout_timing->paint_timing->first_contentful_paint;
  inout_timing->paint_timing->first_contentful_paint.reset();

  // Populate required fields that don't depend on FEtP or FCP.
  PopulateRequiredTimingFields(inout_timing);

  // Reinstate REtP and FCP values.
  inout_timing->paint_timing->first_eligible_to_paint = first_eligible_to_paint;
  inout_timing->paint_timing->first_contentful_paint = first_contentful_paint;

  // Populate |first_paint| field if needed.
  if ((inout_timing->paint_timing->first_image_paint ||
       inout_timing->paint_timing->first_contentful_paint) &&
      !inout_timing->paint_timing->first_paint) {
    inout_timing->paint_timing->first_paint =
        OptionalMin(inout_timing->paint_timing->first_image_paint,
                    inout_timing->paint_timing->first_contentful_paint);
  }
}

// Asynchronously cancels the navigation at WillProcessResponse. Before
// cancelling, simulates loading a main frame resource.
class ResourceLoadingCancellingThrottle
    : public content::TestNavigationThrottle {
 public:
  static void Create(content::NavigationThrottleRegistry& registry) {
    registry.AddThrottle(
        std::make_unique<ResourceLoadingCancellingThrottle>(registry));
  }

  explicit ResourceLoadingCancellingThrottle(
      content::NavigationThrottleRegistry& registry)
      : content::TestNavigationThrottle(registry) {
    SetResponse(TestNavigationThrottle::WILL_PROCESS_RESPONSE,
                TestNavigationThrottle::ASYNCHRONOUS, CANCEL);
  }

  ResourceLoadingCancellingThrottle(const ResourceLoadingCancellingThrottle&) =
      delete;
  ResourceLoadingCancellingThrottle& operator=(
      const ResourceLoadingCancellingThrottle&) = delete;

 private:
  // content::TestNavigationThrottle:
  void OnWillRespond(NavigationThrottle::ThrottleCheckResult result) {
    if (result.action() != CANCEL) {
      return;
    }

    auto* observer = MetricsWebContentsObserver::FromWebContents(
        navigation_handle()->GetWebContents());
    DCHECK(observer);

    // Load a resource for the main frame before it commits.
    std::vector<mojom::ResourceDataUpdatePtr> resources;
    mojom::ResourceDataUpdatePtr resource = mojom::ResourceDataUpdate::New();
    resource->received_data_length = base::KiB(10);
    resource->delta_bytes = base::KiB(10);
    resource->encoded_body_length = base::KiB(10);
    resource->cache_type = mojom::CacheType::kNotCached;
    resource->is_complete = true;
    resource->is_primary_frame_resource = true;
    resources.push_back(std::move(resource));
    auto timing = mojom::PageLoadTimingPtr(std::in_place);
    InitPageLoadTimingForTest(timing.get());
    observer->OnTimingUpdated(
        navigation_handle()->GetRenderFrameHost(), std::move(timing),
        mojom::FrameMetadataPtr(std::in_place),
        std::vector<blink::UseCounterFeature>(), resources,
        mojom::FrameRenderDataUpdatePtr(std::in_place),
        mojom::CpuTimingPtr(std::in_place),
        std::vector<mojom::EventTimingPtr>(), std::nullopt,
        std::vector<mojom::SoftNavigationMetricsPtr>(),
        std::vector<mojom::LargestContentfulPaintTimingPtr>(),
        std::vector<mojom::CustomUserTimingMarkPtr>(),
        mojom::FontLoadingMetricsPtr());
  }
};

// Mock noise provider which always gives a supplied value of noise for the
// heavy ad intervention thresholds.
class MockNoiseProvider
    : public AdsPageLoadMetricsObserver::HeavyAdThresholdNoiseProvider {
 public:
  explicit MockNoiseProvider(base::ByteSize noise)
      : HeavyAdThresholdNoiseProvider(/*use_noise=*/true), noise_(noise) {}
  ~MockNoiseProvider() override = default;

  base::ByteSize GetNetworkThresholdNoiseForFrame() const override {
    return noise_;
  }

 private:
  base::ByteSize noise_;
};

std::string SuffixedHistogram(const std::string& suffix) {
  return base::StringPrintf("PageLoad.Clients.Ads.%s", suffix.c_str());
}

// Verifies that the histograms match what is expected. Frames that should not
// be recorded (due to zero bytes and zero CPU usage) should be not be
// represented in |ad_frames|.
void TestHistograms(const base::HistogramTester& histograms,
                    const ukm::TestAutoSetUkmRecorder& ukm_recorder,
                    const std::vector<ExpectedFrameBytes>& ad_frames,
                    base::ByteSize non_ad_cached,
                    base::ByteSize non_ad_uncached) {
  base::ByteSize total_ad_uncached;
  base::ByteSize total_ad;
  size_t ad_frame_count = 0;

  std::map<base::ByteSize, int> frames_with_total_byte_count;
  std::map<base::ByteSize, int> frames_with_network_byte_count;
  std::map<size_t, int> frames_with_percent_network_count;

  // This map is keyed by (total bytes, network bytes).
  std::map<ExpectedFrameBytes, int> frame_byte_counts;

  // Perform some initial calculations on the number of bytes, of each type,
  // in each ad frame.
  for (const ExpectedFrameBytes& bytes : ad_frames) {
    total_ad_uncached += bytes.uncached;
    total_ad += bytes.cached + bytes.uncached;

    ad_frame_count += 1;

    base::ByteSize total_frame = bytes.cached + bytes.uncached;

    frames_with_total_byte_count[total_frame] += 1;
    frames_with_network_byte_count[bytes.uncached] += 1;
    if (total_frame.is_positive()) {
      frames_with_percent_network_count[(bytes.uncached.InBytes() * 100) /
                                        total_frame.InBytes()] += 1;
    }
    frame_byte_counts[bytes] += 1;
  }

  // Test the histograms.
  histograms.ExpectUniqueSample(SuffixedHistogram("FrameCounts.AdFrames.Total"),
                                ad_frame_count, 1);

  if (ad_frame_count == 0)
    return;

  for (const auto& total_bytes_and_count : frames_with_total_byte_count) {
    histograms.ExpectBucketCount(
        SuffixedHistogram("Bytes.AdFrames.PerFrame.Total2"),
        total_bytes_and_count.first.InKiB(), total_bytes_and_count.second);
  }
  for (const auto& network_bytes_and_count : frames_with_network_byte_count) {
    histograms.ExpectBucketCount(
        SuffixedHistogram("Bytes.AdFrames.PerFrame.Network"),
        network_bytes_and_count.first.InKiB(), network_bytes_and_count.second);
  }

  histograms.ExpectUniqueSample(
      SuffixedHistogram("Bytes.AdFrames.Aggregate.Total2"), total_ad.InKiB(),
      1);
  histograms.ExpectUniqueSample(
      SuffixedHistogram("Bytes.AdFrames.Aggregate.Network"),
      total_ad_uncached.InKiB(), 1);
  histograms.ExpectUniqueSample(
      SuffixedHistogram("Bytes.FullPage.Total2"),
      (non_ad_cached + non_ad_uncached + total_ad).InKiB(), 1);
  histograms.ExpectUniqueSample(SuffixedHistogram("Bytes.FullPage.Network"),
                                (non_ad_uncached + total_ad_uncached).InKiB(),
                                1);
  histograms.ExpectUniqueSample(
      SuffixedHistogram("Bytes.NonAdFrames.Aggregate.Total2"),
      (non_ad_cached + non_ad_uncached).InKiB(), 1);
  if ((total_ad + non_ad_cached + non_ad_uncached).is_positive()) {
    histograms.ExpectUniqueSample(
        SuffixedHistogram("Bytes.FullPage.Total2.PercentAdFrames"),
        total_ad.InBytes() * 100 /
            (total_ad + non_ad_cached + non_ad_uncached).InBytes(),
        1);
  }
  if ((total_ad_uncached + non_ad_uncached).is_positive()) {
    histograms.ExpectUniqueSample(
        SuffixedHistogram("Bytes.FullPage.Network.PercentAdFrames"),
        total_ad_uncached.InBytes() * 100 /
            (total_ad_uncached + non_ad_uncached).InBytes(),
        1);
  }

  // Verify AdFrameLoad UKM metrics.
  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(ad_frame_count, entries.size());

  for (const auto& byte_count : frame_byte_counts) {
    int matching_entries = 0;
    for (const ukm::mojom::UkmEntry* entry : entries) {
      int64_t entry_cache_bytes = *ukm_recorder.GetEntryMetric(
          entry, ukm::builders::AdFrameLoad::kLoading_CacheBytes2Name);
      int64_t entry_network_bytes = *ukm_recorder.GetEntryMetric(
          entry, ukm::builders::AdFrameLoad::kLoading_NetworkBytesName);
      if (entry_cache_bytes == ukm::GetExponentialBucketMinForBytes(
                                   byte_count.first.cached.InBytes()) &&
          entry_network_bytes == ukm::GetExponentialBucketMinForBytes(
                                     byte_count.first.uncached.InBytes())) {
        matching_entries++;
      }
    }
    EXPECT_EQ(matching_entries, byte_count.second);
  }
}

// Waits for an error page for the heavy ad intervention to be navigated to.
class ErrorPageWaiter : public content::WebContentsObserver {
 public:
  explicit ErrorPageWaiter(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}
  ~ErrorPageWaiter() override = default;

  // content::WebContentsObserver:
  void ReadyToCommitNavigation(content::NavigationHandle* handle) override {
    if (handle->GetNetErrorCode() != net::ERR_BLOCKED_BY_CLIENT) {
      is_error_page_ = false;
      return;
    }

    is_error_page_ = true;
    if (quit_closure_)
      std::move(quit_closure_).Run();
  }

  // Immediately returns if we are on an error page.
  void WaitForError() {
    if (is_error_page_)
      return;
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  // Returns if the last observed navigation was an error page.
  bool LastPageWasErrorPage() { return is_error_page_; }

 private:
  base::OnceClosure quit_closure_;
  bool is_error_page_ = false;
};

// Mock frame remote. Processes calls to SendInterventionReport and waits
// for all pending messages to be sent.
class FrameRemoteTester : public content::FakeLocalFrame {
 public:
  FrameRemoteTester() = default;
  ~FrameRemoteTester() override = default;

  void BindPendingReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receivers_.Add(this,
                   mojo::PendingAssociatedReceiver<blink::mojom::LocalFrame>(
                       std::move(handle)));
  }

  // blink::mojom::LocalFrame
  void SendInterventionReport(
      const std::string& id,
      const std::string& message,
      const std::optional<blink::FrameToken>& child_frame_token) override {
    if (id.empty()) {
      if (!on_empty_report_callback_)
        return;

      std::move(on_empty_report_callback_).Run();
      return;
    }

    last_message_ = message;
    had_message_ = true;
  }

  // Sends an empty message and waits for it to be received. Returns true if any
  // other messages were received.
  bool FlushForTesting(RenderFrameHost* render_frame_host) {
    // Run any pending async heavy ad intervention tasks so their Mojo report
    // messages are queued before the empty sentinel report is sent.
    base::RunLoop().RunUntilIdle();
    base::RunLoop run_loop;
    on_empty_report_callback_ = run_loop.QuitClosure();
    render_frame_host->SendInterventionReport("", "", nullptr);
    run_loop.Run();
    int had_message = had_message_;
    had_message_ = false;
    return had_message;
  }

  // Returns the last observed report message and then clears it.
  std::string PopLastInterventionReportMessage() {
    std::string last_message = last_message_;
    last_message_ = "";
    return last_message;
  }

 private:
  bool had_message_ = false;

  // The message string for the last received non-empty intervention report.
  std::string last_message_;
  base::OnceClosure on_empty_report_callback_;
  mojo::AssociatedReceiverSet<blink::mojom::LocalFrame> receivers_;
};

class TestAdsPageLoadMetricsObserver : public AdsPageLoadMetricsObserver {
 public:
  using AdsPageLoadMetricsObserver::AdsPageLoadMetricsObserver;
  void OnMainFrameRectChanged(const gfx::Rect& main_frame_rect) override {
    AdsPageLoadMetricsObserver::OnMainFrameRectChanged(main_frame_rect);
    on_main_frame_rect_changed_called_ = true;
  }
  bool on_main_frame_rect_changed_called() const {
    return on_main_frame_rect_changed_called_;
  }

 private:
  bool on_main_frame_rect_changed_called_ = false;
};

}  // namespace

class AdsPageLoadMetricsObserverTest
    : public subresource_filter::SubresourceFilterTestHarness,
      public blocklist::OptOutBlocklistDelegate,
      public testing::WithParamInterface<bool> {
 public:
  AdsPageLoadMetricsObserverTest()
      : test_blocklist_(
            std::make_unique<heavy_ad_intervention::HeavyAdBlocklist>(
                nullptr,
                base::DefaultClock::GetInstance(),
                this)) {}

  AdsPageLoadMetricsObserverTest(const AdsPageLoadMetricsObserverTest&) =
      delete;
  AdsPageLoadMetricsObserverTest& operator=(
      const AdsPageLoadMetricsObserverTest&) = delete;

  void SetUp() override {
    SetUpScopedFeatureList();
    // Subresource filter indexing is slow. Use a longer timeout.
    base::test::ScopedRunLoopTimeout timeout{FROM_HERE, base::Seconds(45)};
    SubresourceFilterTestHarness::SetUp();
    tester_ = std::make_unique<PageLoadMetricsObserverTester>(
        web_contents(), this,
        base::BindRepeating(&AdsPageLoadMetricsObserverTest::RegisterObservers,
                            base::Unretained(this)));
    ConfigureAsBetterAdsURL(GURL(kAdUrl));

    // Run all sites in dry run mode, so that AdTagging works as expected. In
    // browser environments, all sites activate with dry run by default.
    scoped_configuration().ResetConfiguration(subresource_filter::Configuration(
        subresource_filter::mojom::ActivationLevel::kDryRun,
        subresource_filter::ActivationScope::ALL_SITES,
        subresource_filter::ActivationList::BETTER_ADS));
  }

  // Returns the final RenderFrameHost after navigation commits.
  RenderFrameHost* NavigateFrame(
      const std::string& url,
      content::RenderFrameHost* frame,
      base::TimeTicks nav_start = base::TimeTicks()) {
    std::unique_ptr<NavigationSimulator> navigation_simulator =
        CreateNavigationSimulator(url, frame);
    ;
    if (!nav_start.is_null()) {
      navigation_simulator->SetNavigationStart(nav_start);
    }
    navigation_simulator->Commit();
    return navigation_simulator->GetFinalRenderFrameHost();
  }

  // Returns the final RenderFrameHost after navigation commits.
  RenderFrameHost* NavigateMainFrame(const std::string& url) {
    return NavigateFrame(url, web_contents()->GetPrimaryMainFrame());
  }

  void OnCpuTimingUpdate(RenderFrameHost* render_frame_host,
                         base::TimeDelta cpu_time_spent,
                         base::TimeDelta ad_time_spent = base::TimeDelta()) {
    mojom::CpuTiming cpu_timing(cpu_time_spent, ad_time_spent);
    tester_->SimulateCpuTimingUpdate(cpu_timing, render_frame_host);
  }

  // Sends |total_time| in CPU timing updates spread across a variable amount of
  // 30 second windows to not hit the peak window usage cap for the heavy ad
  // intervention.
  void UseCpuTimeUnderThreshold(RenderFrameHost* render_frame_host,
                                base::TimeDelta total_time) {
    const base::TimeDelta peak_threshold = base::Milliseconds(
        heavy_ad_thresholds::kMaxPeakWindowedPercent * 30000 / 100 - 1);
    for (; total_time > peak_threshold; total_time -= peak_threshold) {
      OnCpuTimingUpdate(render_frame_host, peak_threshold);
      AdvancePageDuration(base::Seconds(31));
    }
    OnCpuTimingUpdate(render_frame_host, total_time);
  }

  void AdvancePageDuration(base::TimeDelta delta) { clock_->Advance(delta); }

  RenderFrameHost* AppendChildFrame(content::RenderFrameHost* parent) {
    if (WithFencedFrames()) {
      return RenderFrameHostTester::For(parent)->AppendFencedFrame();
    }
    return RenderFrameHostTester::For(parent)->AppendChild("frame_name");
  }

  std::unique_ptr<NavigationSimulator> CreateNavigationSimulator(
      const std::string& url,
      content::RenderFrameHost* frame) {
    return NavigationSimulator::CreateRendererInitiated(GURL(url), frame);
  }

  // Returns the final RenderFrameHost after navigation commits.
  RenderFrameHost* CreateAndNavigateSubFrame(
      const std::string& url,
      content::RenderFrameHost* parent,
      base::TimeTicks nav_start_override = base::TimeTicks()) {
    RenderFrameHost* subframe = AppendChildFrame(parent);
    std::unique_ptr<NavigationSimulator> navigation_simulator =
        CreateNavigationSimulator(url, subframe);
    if (!nav_start_override.is_null()) {
      navigation_simulator->SetNavigationStart(nav_start_override);
    }
    navigation_simulator->Commit();

    blink::AssociatedInterfaceProvider* remote_interfaces =
        navigation_simulator->GetFinalRenderFrameHost()
            ->GetRemoteAssociatedInterfaces();
    remote_interfaces->OverrideBinderForTesting(
        blink::mojom::LocalFrame::Name_,
        base::BindRepeating(&FrameRemoteTester::BindPendingReceiver,
                            base::Unretained(&frame_remote_tester_)));
    // The override above will only apply when a new LocalFrame is bound. Reset
    // the existing LocalFrame to force binding of a new LocalFrame.
    RenderFrameHostTester::For(navigation_simulator->GetFinalRenderFrameHost())
        ->ResetLocalFrame();

    return navigation_simulator->GetFinalRenderFrameHost();
  }

  void ResourceDataUpdate(RenderFrameHost* render_frame_host,
                          ResourceCached resource_cached,
                          base::ByteSize resource_size,
                          std::string mime_type = "",
                          bool is_ad_resource = false) {
    std::vector<mojom::ResourceDataUpdatePtr> resources;
    mojom::ResourceDataUpdatePtr resource = mojom::ResourceDataUpdate::New();
    resource->received_data_length =
        resource_cached == ResourceCached::kNotCached ? resource_size
                                                      : base::ByteSize(0);
    resource->delta_bytes = resource->received_data_length;
    resource->encoded_body_length = resource_size;
    resource->reported_as_ad_resource = is_ad_resource;
    resource->is_complete = true;
    switch (resource_cached) {
      case ResourceCached::kNotCached:
        resource->cache_type = mojom::CacheType::kNotCached;
        break;
      case ResourceCached::kCachedHttp:
        resource->cache_type = mojom::CacheType::kHttp;
        break;
      case ResourceCached::kCachedMemory:
        resource->cache_type = mojom::CacheType::kMemory;
        break;
    }
    resource->mime_type = mime_type;
    resource->is_primary_frame_resource = true;
    resource->is_main_frame_resource =
        render_frame_host->GetFrameTreeNodeId() ==
        main_rfh()->GetFrameTreeNodeId();
    resources.push_back(std::move(resource));
    tester_->SimulateResourceDataUseUpdate(resources, render_frame_host);
  }

  // Simulates FirstEligibleToPaint and/or FirstContentfulPaint
  // and then runs a timing update. Note that a simulation of
  // both of these separately one after the other doesn't work because
  // the second call to SimulateTimingUpdate interferes with the results
  // of the first call.
  void SimulateFirstEligibleToPaintOrFirstContentfulPaint(
      RenderFrameHost* frame,
      std::optional<base::TimeDelta> first_eligible_to_paint,
      std::optional<base::TimeDelta> first_contentful_paint) {
    InitPageLoadTimingForTest(&timing_);
    timing_.navigation_start = base::Time::Now();
    timing_.parse_timing->parse_start = kParseStartTime;
    timing_.paint_timing->first_eligible_to_paint = first_eligible_to_paint;
    if (first_contentful_paint.has_value())
      timing_.paint_timing->first_contentful_paint =
          first_contentful_paint.value();
    PopulateRequiredTimingFieldsExceptFEtPAndFCP(&timing_);
    tester()->SimulateTimingUpdate(timing_, frame);
  }

  void SimulateFirstContentfulPaint(
      RenderFrameHost* frame,
      std::optional<base::TimeDelta> first_contentful_paint) {
    SimulateFirstEligibleToPaintOrFirstContentfulPaint(
        frame, first_contentful_paint /* first_eligible_to_paint */,
        first_contentful_paint /* first_contentful_paint */);
  }

  // Given |creative_origin_test|, creates nested frames in the order given in
  // |creative_origin_test.urls|, causes the frame with index
  // |creative_origin_test.creative_index| to paint text first, and verifies
  // that the creative's origin matches
  // |creative_origin_test.expected_origin_status|.
  void TestCreativeOriginStatus(
      const CreativeOriginTest& creative_origin_test) {
    const char kCreativeOriginStatusHistogramId[] =
        "PageLoad.Clients.Ads.FrameCounts.AdFrames.PerFrame."
        "CreativeOriginStatus";

    base::HistogramTester histograms;

    // Navigate main frame.
    RenderFrameHost* main_frame =
        NavigateMainFrame(creative_origin_test.urls.front());
    std::vector<RenderFrameHost*> frames;
    frames.push_back(main_frame);

    // Create and navigate each subframe so that it has the origin given at
    // the corresponding index of |creative_origin_test.urls|.
    RenderFrameHost* current_frame = main_frame;
    for (size_t i = 1; i < creative_origin_test.urls.size(); ++i) {
      // Create subframe and page load timing.
      current_frame = CreateAndNavigateSubFrame(creative_origin_test.urls[i],
                                                current_frame);
      frames.push_back(current_frame);

      // Load bytes in frame.
      ResourceDataUpdate(current_frame, ResourceCached::kNotCached,
                         base::KiB(10));
    }

    // In order to test that |creative_origin_status_| in FrameTreeData is
    // properly computed, we need to simulate first contentful paint for the ad
    // creative first at |kCreativeFCPTime|.
    base::TimeDelta eligible_time = kCreativeEligibleToPaintTime;
    base::TimeDelta fcp_time = kCreativeFCPTime;
    SimulateFirstEligibleToPaintOrFirstContentfulPaint(
        frames[creative_origin_test.creative_index], eligible_time, fcp_time);

    // Now simulate first contentful paint for the other frames at
    // |kOtherFrameFCPTime|.
    eligible_time = kOtherFrameEligibleToPaintTime;
    fcp_time = kOtherFrameFCPTime;

    for (size_t i = 0; i < frames.size(); ++i) {
      if (i == creative_origin_test.creative_index)
        continue;

      SimulateFirstEligibleToPaintOrFirstContentfulPaint(
          frames[i], eligible_time, fcp_time);
    }

    // Navigate again to trigger histograms, then test them.
    NavigateFrame(kNonAdUrl, main_frame);
    histograms.ExpectUniqueSample(kCreativeOriginStatusHistogramId,
                                  creative_origin_test.expected_origin_status,
                                  1);
  }

  // Given |creative_origin_test|, creates nested frames in the order given in
  // |creative_origin_test.urls|, causes the frame with index
  // |creative_origin_test.creative_index| to paint text first, and verifies
  // that the creative's origin matches
  // |creative_origin_test.expected_origin_status|. This test variation has
  // added parameters in the CreativeOriginTestWithThrottling struct, namely
  // a vector of booleans to denote whether the corresponding frame in |urls|
  // is to be throttled, and a single bool indicating whether or not to simulate
  // any first contentful paints, so that the case
  // OriginStatusWithThrottling::kUnknownAndUnthrottled
  // can be tested.
  void TestCreativeOriginStatusWithThrottling(
      const CreativeOriginTestWithThrottling& creative_origin_test) {
    const char kCreativeOriginStatusWithThrottlingHistogramId[] =
        "PageLoad.Clients.Ads.FrameCounts.AdFrames.PerFrame."
        "CreativeOriginStatusWithThrottling";

    base::HistogramTester histograms;

    // Navigate main frame.
    RenderFrameHost* main_frame =
        NavigateMainFrame(creative_origin_test.page_url);

    // Create and navigate each subframe so that it has the origin given at
    // the corresponding index of |frame_origins.subframe_urls|.
    std::vector<RenderFrameHost*> frames;
    RenderFrameHost* current_frame = main_frame;
    for (const std::string& url : creative_origin_test.subframe_urls) {
      // Create subframe and page load timing.
      current_frame = CreateAndNavigateSubFrame(url, current_frame);
      frames.push_back(current_frame);

      // Load bytes in frame.
      ResourceDataUpdate(current_frame, ResourceCached::kNotCached,
                         base::KiB(10));
    }

    // Create a vector of indices to easily ensure frames are processed in
    // correct order. The creative frame must be processed before any of
    // the other ad subframes.
    std::vector<size_t> indices;
    indices.push_back(creative_origin_test.creative_index);
    for (size_t i = 0; i < frames.size(); ++i) {
      if (i == creative_origin_test.creative_index)
        continue;
      indices.push_back(i);
    }

    // In order to test that |creative_origin_status_| and
    // |first_eligible_to_paint_| in FrameTreeData are properly
    // computed, we need to simulate eligibility to paint and first
    // contentful paint for the ad creative, unless it is render-throttled,
    // and then do similarly for the other subframes.
    for (size_t i : indices) {
      bool is_creative = (i == creative_origin_test.creative_index);
      base::TimeDelta eligible_time = is_creative
                                          ? kCreativeEligibleToPaintTime
                                          : kOtherFrameEligibleToPaintTime;
      base::TimeDelta fcp_time =
          is_creative ? kCreativeFCPTime : kOtherFrameFCPTime;

      bool is_throttled = creative_origin_test.throttled[i];
      bool should_paint = creative_origin_test.should_paint;

      if (!is_throttled && should_paint) {
        SimulateFirstEligibleToPaintOrFirstContentfulPaint(
            frames[i], eligible_time, fcp_time);
      } else if (!is_throttled) {
        SimulateFirstEligibleToPaintOrFirstContentfulPaint(
            frames[i], eligible_time, std::nullopt);
      } else {
        SimulateFirstEligibleToPaintOrFirstContentfulPaint(
            frames[i], std::nullopt, std::nullopt);
      }
    }

    // Navigate again to trigger histograms, then test them.
    NavigateFrame(kNonAdUrl, main_frame);
    histograms.ExpectUniqueSample(
        kCreativeOriginStatusWithThrottlingHistogramId,
        creative_origin_test.expected_origin_status, 1);
  }

  PageLoadMetricsObserverTester* tester() { return tester_.get(); }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  const ukm::TestAutoSetUkmRecorder& test_ukm_recorder() const {
    return test_ukm_recorder_;
  }

  heavy_ad_intervention::HeavyAdBlocklist* blocklist() {
    return test_blocklist_.get();
  }

  // Flushes all intervention report messages and returns a bool if there was
  // a message.
  bool HasInterventionReportsAfterFlush(RenderFrameHost* render_frame_host) {
    return frame_remote_tester_.FlushForTesting(render_frame_host);
  }

  std::string PopLastInterventionReportMessage() {
    return frame_remote_tester_.PopLastInterventionReportMessage();
  }

  void OverrideWithMockClock() {
    clock_ = std::make_unique<base::SimpleTestTickClock>();
    clock_->SetNowTicks(base::TimeTicks::Now());
  }

  void OverrideHeavyAdNoiseProvider(
      std::unique_ptr<MockNoiseProvider> noise_provider) {
    ads_observer_->SetHeavyAdThresholdNoiseProviderForTesting(
        std::move(noise_provider));
  }

  // Given the prefix of the CPU TotalUsage2 histogram to check, either
  // "FullPage" or "AdFrames.PerFrame", as well as the suffix for distinguishing
  // between "Activated" and "Unactivated" (blank if none), will check the
  // relevant histogram, ensuring it's empty if there is no task_time, or it
  // has the correct task_time for the tasks performed otherwise.
  void CheckTotalUsageHistogram(std::string prefix,
                                std::optional<int> task_time,
                                std::string suffix = "") {
    suffix = suffix.empty() ? "" : "." + suffix;
    if (task_time.has_value()) {
      histogram_tester().ExpectUniqueSample(
          SuffixedHistogram("Cpu." + prefix + ".TotalUsage2" + suffix),
          task_time.value(), 1);
    } else {
      histogram_tester().ExpectTotalCount(
          SuffixedHistogram("Cpu." + prefix + ".TotalUsage2" + suffix), 0);
    }
  }

  // A shortcut that given pre- and post-activation task time (if they exist),
  // will check the three relevant TotalUsage histograms.
  void CheckActivatedTotalUsageHistograms(std::optional<int> pre_task_time,
                                          std::optional<int> post_task_time) {
    std::optional<int> total_task_time;
    if (pre_task_time.has_value() || post_task_time.has_value())
      total_task_time = pre_task_time.value_or(0) + post_task_time.value_or(0);

    CheckTotalUsageHistogram("AdFrames.PerFrame", total_task_time, "Activated");
    CheckTotalUsageHistogram("AdFrames.PerFrame", pre_task_time,
                             "Activated.PreActivation");
    CheckTotalUsageHistogram("AdFrames.PerFrame", post_task_time,
                             "Activated.PostActivation");
  }

 protected:
  virtual void SetUpScopedFeatureList() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {
            {blink::features::kFencedFrames,
             {{"implementation_type", "mparch"}}},
        },
        {});
  }

  bool WithFencedFrames() { return GetParam(); }

  TestAdsPageLoadMetricsObserver* GetAdsObserver() const {
    return static_cast<TestAdsPageLoadMetricsObserver*>(ads_observer_.get());
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<PageLoadMetricsObserverTester> tester_;

 private:
  // SubresourceFilterTestHarness::
  void AppendCustomNavigationThrottles(
      content::NavigationThrottleRegistry& registry) override {
    if (registry.GetNavigationHandle().IsInMainFrame()) {
      MetricsNavigationThrottle::CreateAndAdd(registry);
    }
  }

  void RegisterObservers(PageLoadTracker* tracker) {
    // A prerendered page starts out hidden.
    const bool is_in_foreground =
        tracker->GetVisibilityTracker().currently_in_foreground();
    auto observer = std::make_unique<TestAdsPageLoadMetricsObserver>(
        /*heavy_ad_service=*/nullptr,
        /*history_service=*/nullptr,
        base::BindRepeating([]() { return std::string("en-US"); }),
        is_in_foreground, clock_.get(), test_blocklist_.get());
    // Mock the noise provider to make tests deterministic. Tests can override
    // this again to test non-zero noise.
    observer->SetHeavyAdThresholdNoiseProviderForTesting(
        std::make_unique<MockNoiseProvider>(/*noise=*/base::ByteSize(0)));

    // Install the observer into each PageLoadTracker, but as now tests are
    // interested only in behaviors of the observer for the outermost page,
    // we'd take the only pointer of the outermost tracker.
    if (tracker->IsOutermostTracker()) {
      ads_observer_ = observer.get();
    }

    tracker->AddObserver(std::move(observer));

    // Swap out the ui::ScopedVisibilityTracker to use the test clock.
    if (clock_) {
      ui::ScopedVisibilityTracker visibility_tracker(clock_.get(),
                                                     is_in_foreground);
      tracker->SetVisibilityTrackerForTesting(visibility_tracker);
    }
  }

  std::unique_ptr<heavy_ad_intervention::HeavyAdBlocklist> test_blocklist_;
  base::HistogramTester histogram_tester_;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder_;
  FrameRemoteTester frame_remote_tester_;
  mojom::PageLoadTiming timing_;

  // The clock used by the ui::ScopedVisibilityTracker and PageAdDensityTracker,
  // assigned if non-null.
  std::unique_ptr<base::SimpleTestTickClock> clock_;

  // A pointer to the AdsPageLoadMetricsObserver used by the tests.
  raw_ptr<AdsPageLoadMetricsObserver, AcrossTasksDanglingUntriaged>
      ads_observer_ = nullptr;
};

INSTANTIATE_TEST_SUITE_P(All, AdsPageLoadMetricsObserverTest, testing::Bool());

TEST_P(AdsPageLoadMetricsObserverTest, PageWithNoAds) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* frame1 = CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  RenderFrameHost* frame2 = CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(frame1, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(frame2, ResourceCached::kNotCached, base::KiB(10));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 std::vector<ExpectedFrameBytes>(),
                 /*non_ad_cached=*/base::ByteSize(0),
                 /*non_ad_uncached=*/base::KiB(30));

  // Verify that other UMA wasn't written.
  histogram_tester().ExpectTotalCount(
      "PageLoad.Clients.Ads.Bytes.AdFrames.Aggregate.Total", 0);
}

// Regression test for https://crbug.com/502327205.
// Verifies that `OnTimingUpdated` messages containing outermost main frame
// metadata (e.g., `main_frame_rect`) are rejected if they originate from a
// fenced frame. This simulates a compromised renderer attempting to spoof
// metadata that should only be reported by the outermost main frame. We verify
// that a bad message is reported and that the observer is not notified.
TEST_P(AdsPageLoadMetricsObserverTest,
       CompromisedRendererSendsMainFrameMetadataFromFencedFrame) {
  if (!WithFencedFrames()) {
    GTEST_SKIP() << "Test requires fenced frames";
  }

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(main_frame);
  RenderFrameHost* fenced_frame = rfh_tester->AppendFencedFrame();
  fenced_frame = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL(kNonAdUrl), fenced_frame);

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;

  mojom::PageLoadTiming timing;
  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = base::Time::FromSecondsSinceUnixEpoch(2);

  // Simulate a compromised renderer's message from a fenced frame that sets the
  // main frame rectangle.
  mojom::FrameMetadata metadata;
  metadata.main_frame_rect = gfx::Rect(100, 100);

  tester_->metrics_web_contents_observer()->OnTimingUpdated(
      fenced_frame, timing.Clone(), metadata.Clone(), {},
      std::vector<mojom::ResourceDataUpdatePtr>(),
      mojom::FrameRenderDataUpdate::New(), mojom::CpuTiming::New(),
      std::vector<mojom::EventTimingPtr>(), std::nullopt,
      std::vector<mojom::SoftNavigationMetricsPtr>(),
      std::vector<mojom::LargestContentfulPaintTimingPtr>(),
      std::vector<mojom::CustomUserTimingMarkPtr>(),
      mojom::FontLoadingMetricsPtr());

  // Verify that a bad message was received.
  EXPECT_TRUE(!bad_message_observer.WaitForBadMessage().empty());

  // Verify that the observer was not notified of the main frame rect change.
  EXPECT_FALSE(GetAdsObserver()->on_main_frame_rect_changed_called());
}

TEST_P(AdsPageLoadMetricsObserverTest, PageWithAds) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* frame1 = CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  RenderFrameHost* frame2 = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(frame1, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(frame2, ResourceCached::kNotCached, base::KiB(10));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(10)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(20));
}

TEST_P(AdsPageLoadMetricsObserverTest, PageWithAdsButNoAdFrame) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(40),
                     /*mime_type=*/"", /*is_ad_resource=*/false);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);
  ResourceDataUpdate(main_frame, ResourceCached::kCachedHttp, base::KiB(30),
                     /*mime_type=*/"", /*is_ad_resource=*/false);
  ResourceDataUpdate(main_frame, ResourceCached::kCachedHttp, base::KiB(20),
                     /*mime_type=*/"", /*is_ad_resource=*/true);

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(), {},
                 /*non_ad_cached=*/base::KiB(50),
                 /*non_ad_uncached=*/base::KiB(50));

  // We expect the ad bytes percentages to be correctly reported, even though
  // there was no ad frame.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AllPages.PercentNetworkBytesAds"), 20, 1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AllPages.PercentTotalBytesAds"), 30, 1);

  // Verify that the non-ad network bytes were recorded correctly.
  histogram_tester().ExpectUniqueSample(
      "PageLoad.Clients.Ads.AllPages.NonAdNetworkBytes", 40, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest, AdFrameMimeTypeBytes) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(
      ad_frame, ResourceCached::kNotCached, /*resource_size=*/base::KiB(10),
      /*mime_type=*/"application/javascript", /*is_ad_resource=*/true);
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     /*resource_size=*/base::KiB(20),
                     /*mime_type=*/"image/png", /*is_ad_resource=*/true);
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     /*resource_size=*/base::KiB(30),
                     /*mime_type=*/"video/webm", /*is_ad_resource=*/true);

  // Cached resource not counted.
  ResourceDataUpdate(ad_frame, ResourceCached::kCachedHttp,
                     /*resource_size=*/base::KiB(40),
                     /*mime_type=*/"video/webm", /*is_ad_resource=*/true);

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);
  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kLoading_JavascriptBytesName,
      ukm::GetExponentialBucketMinForBytes(10 * 1024));
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kLoading_ImageBytesName,
      ukm::GetExponentialBucketMinForBytes(20 * 1024));
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kLoading_VideoBytesName,
      ukm::GetExponentialBucketMinForBytes(30 * 1024));
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kLoading_NetworkBytesName,
      ukm::GetExponentialBucketMinForBytes(60 * 1024));
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kLoading_CacheBytes2Name,
      ukm::GetExponentialBucketMinForBytes(40 * 1024));
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kLoading_NumResourcesName,
      4);
}

TEST_P(AdsPageLoadMetricsObserverTest, ResourceBeforeAdFrameCommits) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));

  // Create subframe and load resource before commit.
  RenderFrameHost* subframe = AppendChildFrame(main_frame);
  auto navigation_simulator = CreateNavigationSimulator(kAdUrl, subframe);
  ResourceDataUpdate(subframe, ResourceCached::kNotCached, base::KiB(10));
  navigation_simulator->Commit();

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(10)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(10));
}

// Test that the cross-origin ad subframe navigation metric works as it's
// supposed to, triggering a false addition with each ad that's in the same
// origin as the main page, and a true when when the ad has a separate origin.
TEST_P(AdsPageLoadMetricsObserverTest, AdsOriginStatusMetrics) {
  const char kCrossOriginHistogramId[] =
      "PageLoad.Clients.Ads.FrameCounts.AdFrames.PerFrame."
      "OriginStatus";

  // Test that when the main frame origin is different from a direct ad
  // subframe it is correctly identified as cross-origin, but do not count
  // indirect ad subframes.
  {
    base::HistogramTester histograms;
    ukm::TestAutoSetUkmRecorder ukm_recorder;
    RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
    RenderFrameHost* ad_sub_frame =
        CreateAndNavigateSubFrame(kAdUrl, main_frame);
    ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
    ResourceDataUpdate(ad_sub_frame, ResourceCached::kNotCached, base::KiB(10));
    ResourceDataUpdate(CreateAndNavigateSubFrame(kAdUrl, ad_sub_frame),
                       ResourceCached::kNotCached, base::KiB(10));
    // Trigger histograms by navigating away, then test them.
    NavigateFrame(kAdUrl, main_frame);
    histograms.ExpectUniqueSample(kCrossOriginHistogramId, OriginStatus::kCross,
                                  1);
    auto entries =
        ukm_recorder.GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName);
    EXPECT_EQ(1u, entries.size());
    ukm_recorder.ExpectEntryMetric(
        entries.front(), ukm::builders::AdFrameLoad::kStatus_CrossOriginName,
        static_cast<int64_t>(OriginStatus::kCross));
  }

  // Add a non-ad subframe and an ad subframe and make sure the total count
  // only adjusts by one.
  {
    base::HistogramTester histograms;
    ukm::TestAutoSetUkmRecorder ukm_recorder;
    RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
    ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
    ResourceDataUpdate(CreateAndNavigateSubFrame(kAdUrl, main_frame),
                       ResourceCached::kNotCached, base::KiB(10));
    ResourceDataUpdate(CreateAndNavigateSubFrame(kNonAdUrl, main_frame),
                       ResourceCached::kNotCached, base::KiB(10));
    // Trigger histograms by navigating away, then test them.
    NavigateFrame(kAdUrl, main_frame);
    histograms.ExpectUniqueSample(kCrossOriginHistogramId, OriginStatus::kCross,
                                  1);
    auto entries =
        ukm_recorder.GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName);
    EXPECT_EQ(1u, entries.size());
    ukm_recorder.ExpectEntryMetric(
        entries.front(), ukm::builders::AdFrameLoad::kStatus_CrossOriginName,
        static_cast<int64_t>(OriginStatus::kCross));
  }

  // Add an ad subframe in the same origin as the parent frame and make sure it
  // gets identified as non-cross-origin. Note: top-level navigations are never
  // considered to be ads.
  {
    base::HistogramTester histograms;
    ukm::TestAutoSetUkmRecorder ukm_recorder;
    RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrlSameOrigin);
    ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
    ResourceDataUpdate(CreateAndNavigateSubFrame(kAdUrl, main_frame),
                       ResourceCached::kNotCached, base::KiB(10));
    // Trigger histograms by navigating away, then test them.
    NavigateFrame(kAdUrl, main_frame);
    histograms.ExpectUniqueSample(kCrossOriginHistogramId, OriginStatus::kSame,
                                  1);
    auto entries =
        ukm_recorder.GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName);
    EXPECT_EQ(1u, entries.size());
    ukm_recorder.ExpectEntryMetric(
        entries.front(), ukm::builders::AdFrameLoad::kStatus_CrossOriginName,
        static_cast<int64_t>(OriginStatus::kSame));
  }
}

TEST_P(AdsPageLoadMetricsObserverTest, PageWithAdFrameThatRenavigates) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // Navigate the ad frame again.
  ad_frame = NavigateFrame(kAdUrl, ad_frame);

  // In total, 30KB for entire page and 20 in one ad frame.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(20)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(10));
}

TEST_P(AdsPageLoadMetricsObserverTest, PageWithNonAdFrameThatRenavigatesToAd) {
  // Main frame.
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  // Sub frame that is not an ad.
  RenderFrameHost* sub_frame = CreateAndNavigateSubFrame(kNonAdUrl, main_frame);

  // Child of the sub-frame that is an ad.
  RenderFrameHost* sub_frame_child_ad =
      CreateAndNavigateSubFrame(kAdUrl, sub_frame);

  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(sub_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(sub_frame_child_ad, ResourceCached::kNotCached,
                     base::KiB(10));

  // Navigate the subframe again, this time it's an ad.
  sub_frame = NavigateFrame(kAdUrl, sub_frame);
  ResourceDataUpdate(sub_frame, ResourceCached::kNotCached, base::KiB(10));

  // In total, 40KB was loaded for the entire page and 20KB from ad
  // frames (the original child ad frame and the renavigated frame which
  // turned into an ad).

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(
      histogram_tester(), test_ukm_recorder(),
      {{base::ByteSize(0), base::KiB(10)}, {base::ByteSize(0), base::KiB(10)}},
      /*non_ad_cached=*/base::KiB(0),
      /*non_ad_uncached=*/base::KiB(20));
}

TEST_P(AdsPageLoadMetricsObserverTest, CountAbortedNavigation) {
  // If the first navigation in a frame is aborted, keep track of its bytes.
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));

  // Create an ad subframe that aborts before committing.
  RenderFrameHost* subframe_ad = AppendChildFrame(main_frame);
  auto navigation_simulator = CreateNavigationSimulator(kAdUrl, subframe_ad);
  // The sub-frame renavigates before it commits.
  navigation_simulator->Start();
  UpdateToAdFrame(subframe_ad);
  navigation_simulator->Fail(net::ERR_ABORTED);

  // Load resources for the aborted frame (e.g., simulate the navigation
  // aborting due to a doc.write during provisional navigation). They should
  // be counted.
  ResourceDataUpdate(subframe_ad, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(subframe_ad, ResourceCached::kNotCached, base::KiB(10));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(20)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(10));
}

TEST_P(AdsPageLoadMetricsObserverTest, CountAbortedSecondNavigationForFrame) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));

  // Sub frame that is not an ad.
  RenderFrameHost* sub_frame = CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  ResourceDataUpdate(sub_frame, ResourceCached::kNotCached, base::KiB(10));

  // Now navigate (and abort) the subframe to an ad.
  auto navigation_simulator = CreateNavigationSimulator(kAdUrl, sub_frame);
  // The sub-frame renavigates before it commits.
  navigation_simulator->Start();
  UpdateToAdFrame(sub_frame);
  navigation_simulator->Fail(net::ERR_ABORTED);

  // Load resources for the aborted frame (e.g., simulate the navigation
  // aborting due to a doc.write during provisional navigation). Since the
  // frame attempted to load an ad, the frame is tagged forever as an ad.
  ResourceDataUpdate(sub_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(sub_frame, ResourceCached::kNotCached, base::KiB(10));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(20)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(20));
}

TEST_P(AdsPageLoadMetricsObserverTest, TwoResourceLoadsBeforeCommit) {
  // Main frame.
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));

  // Now open a subframe and have its resource load before notification of
  // navigation finishing.
  RenderFrameHost* subframe_ad = AppendChildFrame(main_frame);
  auto navigation_simulator = CreateNavigationSimulator(kAdUrl, subframe_ad);
  ResourceDataUpdate(subframe_ad, ResourceCached::kNotCached, base::KiB(10));

  // The sub-frame renavigates before it commits.
  navigation_simulator->Start();
  UpdateToAdFrame(subframe_ad);
  navigation_simulator->Fail(net::ERR_ABORTED);

  // Renavigate the subframe to a successful commit. But again, the resource
  // loads before the observer sees the finished navigation.
  ResourceDataUpdate(subframe_ad, ResourceCached::kNotCached, base::KiB(10));
  NavigateFrame(kAdUrl, subframe_ad);

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(20)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(10));
}

TEST_P(AdsPageLoadMetricsObserverTest, MainFrameResource) {
  // Start main-frame navigation
  auto navigation_simulator = CreateNavigationSimulator(
      kNonAdUrl, web_contents()->GetPrimaryMainFrame());
  navigation_simulator->Start();
  navigation_simulator->Commit();

  ResourceDataUpdate(navigation_simulator->GetFinalRenderFrameHost(),
                     ResourceCached::kNotCached, base::KiB(10));

  NavigateMainFrame(kNonAdUrl);

  // We only log histograms if we observed bytes for the page. Verify that the
  // main frame resource was properly tracked and attributed.
  histogram_tester().ExpectUniqueSample(
      "PageLoad.Clients.Ads.FrameCounts.AdFrames.Total", 0, 1);

  // Verify that this histogram is also recorded for the Visible and NonVisible
  // suffixes.
  histogram_tester().ExpectTotalCount(
      "PageLoad.Clients.Ads.Visible.FrameCounts.AdFrames.Total", 1);
  histogram_tester().ExpectTotalCount(
      "PageLoad.Clients.Ads.NonVisible.FrameCounts.AdFrames.Total", 1);

  // Verify that the ad bytes percentages were recorded as zero.
  histogram_tester().ExpectUniqueSample(
      "PageLoad.Clients.Ads.AllPages.PercentNetworkBytesAds", 0, 1);
  histogram_tester().ExpectUniqueSample(
      "PageLoad.Clients.Ads.AllPages.PercentTotalBytesAds", 0, 1);

  // Verify that the non-ad bytes were recorded correctly.
  histogram_tester().ExpectUniqueSample(
      "PageLoad.Clients.Ads.AllPages.NonAdNetworkBytes", 10, 1);

  // AverageViewportAdDensity should not be recorded for a page with no density
  // data.
  histogram_tester().ExpectTotalCount(
      "PageLoad.Clients.Ads.AverageViewportAdDensity", 0);

  // There are three FrameCounts.AdFrames.Total histograms (one for each
  // visibility type) and three AllPages histograms. There shouldn't be any
  // other histograms for a page with no ad resources.
  EXPECT_EQ(6u, histogram_tester()
                    .GetTotalCountsForPrefix("PageLoad.Clients.Ads.")
                    .size());
  EXPECT_EQ(0u, test_ukm_recorder()
                    .GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName)
                    .size());
}

TEST_P(AdsPageLoadMetricsObserverTest, NoBytesLoaded_NoHistogramsRecorded) {
  // Start main-frame navigation
  auto navigation_simulator = CreateNavigationSimulator(
      kNonAdUrl, web_contents()->GetPrimaryMainFrame());
  navigation_simulator->Start();
  navigation_simulator->Commit();

  NavigateMainFrame(kNonAdUrl);

  // AverageViewportAdDensity should not be recorded for a page with no density
  // data.
  histogram_tester().ExpectTotalCount(
      "PageLoad.Clients.Ads.AverageViewportAdDensity", 0);

  // Other histograms should not be recorded for a page with no bytes.
  EXPECT_EQ(0u, histogram_tester()
                    .GetTotalCountsForPrefix("PageLoad.Clients.Ads.")
                    .size());
  EXPECT_EQ(0u, test_ukm_recorder()
                    .GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName)
                    .size());
}

// Make sure that ads histograms aren't recorded if the tracker never commits
// (see https://crbug.com/723219).
TEST_P(AdsPageLoadMetricsObserverTest, NoHistogramWithoutCommit) {
  {
    // Once the metrics observer has the GlobalRequestID, throttle.
    content::TestNavigationThrottleInserter throttle_inserter(
        web_contents(),
        base::BindRepeating(&ResourceLoadingCancellingThrottle::Create));

    // Start main-frame navigation. The commit will defer after calling
    // WillProcessNavigationResponse, it will load a resource, and then the
    // throttle will cancel the commit.
    SimulateNavigateAndCommit(GURL(kNonAdUrl), main_rfh());
  }

  // Force navigation to a new page to make sure OnComplete() runs for the
  // previous failed navigation.
  NavigateMainFrame(kNonAdUrl);

  // There shouldn't be any histograms for an aborted main frame.
  EXPECT_EQ(0u, histogram_tester()
                    .GetTotalCountsForPrefix("PageLoad.Clients.Ads.")
                    .size());
  EXPECT_EQ(0u, test_ukm_recorder()
                    .GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName)
                    .size());
}

TEST_P(AdsPageLoadMetricsObserverTest,
       SubresourceFilterDisabled_NoAdsDetected) {
  // Setup the subresource filter as disabled on all sites.
  scoped_configuration().ResetConfiguration(subresource_filter::Configuration(
      subresource_filter::mojom::ActivationLevel::kDisabled,
      subresource_filter::ActivationScope::ALL_SITES,
      subresource_filter::ActivationList::BETTER_ADS));

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 std::vector<ExpectedFrameBytes>(),
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(20));

  // Verify that other UMA wasn't written.
  histogram_tester().ExpectTotalCount(
      "PageLoad.Clients.Ads.Bytes.AdFrames.Aggregate.Total", 0);
}

// Frames that are disallowed (and filtered) by the subresource filter should
// not be counted.
TEST_P(AdsPageLoadMetricsObserverTest, FilterAds_DoNotLogMetrics) {
  // Setup the subresource filter in non-dryrun mode to trigger on a site.
  scoped_configuration().ResetConfiguration(subresource_filter::Configuration(
      subresource_filter::mojom::ActivationLevel::kEnabled,
      subresource_filter::ActivationScope::ACTIVATION_LIST,
      subresource_filter::ActivationList::BETTER_ADS));

  ConfigureAsBetterAdsURL(GURL(kNonAdUrl));
  NavigateMainFrame(kNonAdUrl);

  ResourceDataUpdate(main_rfh(), ResourceCached::kNotCached, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/false);

  RenderFrameHost* subframe = AppendChildFrame(main_rfh());
  std::unique_ptr<NavigationSimulator> simulator =
      CreateNavigationSimulator(kDefaultDisallowedUrl, subframe);
  ResourceDataUpdate(subframe, ResourceCached::kNotCached, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);
  simulator->Commit();

  EXPECT_NE(content::NavigationThrottle::PROCEED,
            simulator->GetLastThrottleCheckResult());

  NavigateMainFrame(kNonAdUrl);

  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("FrameCounts.AdFrames.Total"), 0);
}

// Per-frame histograms recorded when root ad frame is destroyed.
TEST_P(AdsPageLoadMetricsObserverTest,
       FrameDestroyed_PerFrameHistogramsLogged) {
  // TODO(crbug.com/40216775): RenderFrameHostTester::Detach() doesn't
  // work well with FencedFrames. Find a graceful way to detach it and enable
  // the test.
  if (WithFencedFrames())
    return;
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  RenderFrameHost* child_ad_frame = CreateAndNavigateSubFrame(kAdUrl, ad_frame);

  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));

  // Add some data to the ad frame so it gets reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(child_ad_frame, ResourceCached::kNotCached, base::KiB(10));

  {
    content::RenderFrameDeletedObserver observer(child_ad_frame);
    // Just delete the child frame this time.
    content::RenderFrameHostTester::For(child_ad_frame)->Detach();
    observer.WaitUntilDeleted();
  }

  // Verify per-frame histograms not recorded.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Bytes.AdFrames.PerFrame.Total2"), 0);

  {
    content::RenderFrameDeletedObserver observer(ad_frame);
    // Delete the root ad frame.
    content::RenderFrameHostTester::For(ad_frame)->Detach();
    observer.WaitUntilDeleted();
  }

  // Verify per-frame histograms are recorded.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Bytes.AdFrames.PerFrame.Total2"), 20, 1);

  // Verify page totals not reported yet.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("FrameCounts.AdFrames.Total"), 0);

  NavigateMainFrame(kNonAdUrl);

  // Verify histograms are logged correctly for the whole page.
  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(20)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(10));
}

TEST_P(AdsPageLoadMetricsObserverTest,
       FrameAbortsCommitMatchingAllowedRule_FrameTracked) {
  RenderFrameHost* main_frame = NavigateMainFrame(kAdUrl);

  // Create a frame that is tagged as ad.
  RenderFrameHost* subframe = AppendChildFrame(main_frame);
  auto navigation_simulator =
      CreateNavigationSimulator("https://foo.com", subframe);
  UpdateToAdFrame(subframe);
  navigation_simulator->Commit();

  subframe = navigation_simulator->GetFinalRenderFrameHost();

  RenderFrameHost* nested_subframe =
      CreateAndNavigateSubFrame(kNonAdUrl, subframe);

  // Navigate the frame same-origin to a url matching an allowlist rule, but
  // abort the navigation so it does not commit.
  auto navigation_simulator2 = CreateNavigationSimulator(kAllowedUrl, subframe);
  navigation_simulator2->ReadyToCommit();
  navigation_simulator2->AbortCommit();

  // Verify per-frame metrics were not flushed.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("FrameCounts.IgnoredByRestrictedAdTagging"), 0);

  // Update the nested subframe. If the frame was untracked the underlying
  // object would be deleted.
  ResourceDataUpdate(nested_subframe, ResourceCached::kNotCached,
                     base::KiB(10));

  NavigateMainFrame(kNonAdUrl);

  // Verify histograms for the frame.
  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(10)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(0));
}

// Tests that a non ad frame that is deleted does not cause any unspecified
// behavior (see https://crbug.com/973954).
TEST_P(AdsPageLoadMetricsObserverTest, NonAdFrameDestroyed_FrameDeleted) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* vanilla_frame =
      CreateAndNavigateSubFrame(kNonAdUrl, main_frame);

  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));

  content::RenderFrameDeletedObserver observer(vanilla_frame);
  content::RenderFrameHostTester::For(vanilla_frame)->Detach();
  observer.WaitUntilDeleted();

  NavigateMainFrame(kNonAdUrl);
}

// Tests that main frame ad bytes are recorded correctly.
TEST_P(AdsPageLoadMetricsObserverTest, MainFrameAdBytesRecorded) {
  NavigateMainFrame(kNonAdUrl);

  ResourceDataUpdate(main_rfh(), ResourceCached::kNotCached, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);
  ResourceDataUpdate(main_rfh(), ResourceCached::kCachedHttp, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);

  RenderFrameHost* subframe = AppendChildFrame(main_rfh());
  std::unique_ptr<NavigationSimulator> simulator =
      CreateNavigationSimulator(kDefaultDisallowedUrl, subframe);
  ResourceDataUpdate(subframe, ResourceCached::kNotCached, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);
  ResourceDataUpdate(subframe, ResourceCached::kCachedHttp, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);
  simulator->Commit();

  NavigateMainFrame(kNonAdUrl);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Bytes.MainFrame.Ads.Total2"), 20, 1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Bytes.MainFrame.Ads.Network"), 10, 1);

  // Verify page total for network bytes.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Resources.Bytes.Ads2"), 20, 1);

  // Verify main frame ad bytes recorded in UKM.
  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdPageLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  EXPECT_EQ(
      *test_ukm_recorder().GetEntryMetric(
          entries.front(), ukm::builders::AdPageLoad::kMainframeAdBytesName),
      ukm::GetExponentialBucketMinForBytes(10 * 1024));
}

// Tests that memory cache ad bytes are recorded correctly.
TEST_P(AdsPageLoadMetricsObserverTest, MemoryCacheAdBytesRecorded) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* frame1 = CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  RenderFrameHost* frame2 = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(frame1, ResourceCached::kCachedMemory, base::KiB(10));
  ResourceDataUpdate(frame2, ResourceCached::kCachedMemory, base::KiB(10));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::KiB(10), base::ByteSize(0)}},
                 /*non_ad_cached=*/base::KiB(10),
                 /*non_ad_uncached=*/base::KiB(10));
}

// UKM metrics for ad page load are recorded correctly.
// TODO(crbug.com/40669132) test is flaky on bots.
TEST_P(AdsPageLoadMetricsObserverTest, AdPageLoadUKM) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  mojom::PageLoadTiming timing;
  InitPageLoadTimingForTest(&timing);
  timing.navigation_start = base::Time::Now();
  timing.parse_timing->parse_start = base::Milliseconds(10);
  timing.response_start = base::Seconds(0);
  PopulateRequiredTimingFields(&timing);
  tester()->SimulateTimingUpdate(timing);
  ResourceDataUpdate(
      main_rfh(), ResourceCached::kNotCached, /*resource_size=*/base::KiB(10),
      /*mime_type=*/"application/javascript", /*is_ad_resource=*/false);
  ResourceDataUpdate(
      main_rfh(), ResourceCached::kNotCached, /*resource_size=*/base::KiB(10),
      /*mime_type=*/"application/javascript", /*is_ad_resource=*/true);
  ResourceDataUpdate(main_rfh(), ResourceCached::kNotCached,
                     /*resource_size=*/base::KiB(10),
                     /*mime_type=*/"video/webm", /*is_ad_resource=*/true);

  // Update cpu timings.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));
  OnCpuTimingUpdate(main_rfh(), base::Milliseconds(500));
  NavigateMainFrame(kNonAdUrl);

  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdPageLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());

  EXPECT_EQ(*test_ukm_recorder().GetEntryMetric(
                entries.front(), ukm::builders::AdPageLoad::kTotalBytesName),
            30);
  EXPECT_EQ(*test_ukm_recorder().GetEntryMetric(
                entries.front(), ukm::builders::AdPageLoad::kAdBytesName),
            20);
  EXPECT_EQ(
      *test_ukm_recorder().GetEntryMetric(
          entries.front(), ukm::builders::AdPageLoad::kAdJavascriptBytesName),
      10);
  EXPECT_EQ(*test_ukm_recorder().GetEntryMetric(
                entries.front(), ukm::builders::AdPageLoad::kAdVideoBytesName),
            10);
  EXPECT_EQ(
      *test_ukm_recorder().GetEntryMetric(
          entries.front(), ukm::builders::AdPageLoad::kMainframeAdBytesName),
      ukm::GetExponentialBucketMinForBytes(20 * 1024));
  EXPECT_EQ(*ukm_recorder.GetEntryMetric(
                entries.front(), ukm::builders::AdPageLoad::kAdCpuTimeName),
            500);
}

TEST_P(AdsPageLoadMetricsObserverTest, ZeroBytesZeroCpuUseFrame_NotRecorded) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  CreateAndNavigateSubFrame(kAdUrl, main_frame);

  NavigateFrame(kNonAdUrl, main_frame);

  // We expect frames with no bytes and no CPU usage to be ignored
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("FrameCounts.AdFrames.Total"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest, ZeroBytesNonZeroCpuFrame_Recorded) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));

  // Use CPU but maintain zero bytes in the ad frame
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));

  NavigateFrame(kNonAdUrl, main_frame);

  // We expect the frame to be recorded as it has non-zero CPU usage
  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::ByteSize(0)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(10));

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.FullPage.TotalUsage2"), 1000, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest, TestCpuTimingMetricsWindowUnactivated) {
  OverrideWithMockClock();
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add some data to the ad frame so it gets reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // Perform some updates on ad and non-ad frames. Usage 1%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  // Advance time by twelve seconds.
  AdvancePageDuration(base::Seconds(12));

  // Do some more work on the ad frame. Usage 5%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));

  // Advance time by twelve more seconds.
  AdvancePageDuration(base::Seconds(12));

  // Do some more work on the ad frame. Usage 8%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));

  // Advance time by twelve more seconds.
  AdvancePageDuration(base::Seconds(12));

  // Perform some updates on ad and non-ad frames. Usage 10%/13%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));
  OnCpuTimingUpdate(main_frame, base::Milliseconds(1000));

  // Advance time by twelve more seconds.
  AdvancePageDuration(base::Seconds(12));

  // Perform some updates on ad and non-ad frames. Usage 8%/11%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  // Navigate away and check the peak windowed cpu usage.
  NavigateFrame(kNonAdUrl, main_frame);

  // 10% is the maximum for the individual ad frame.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.AdFrames.PerFrame.PeakWindowedPercent2"), 10, 1);

  // 13% is the maximum for all frames (including main).
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.FullPage.PeakWindowedPercent2"), 13, 1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.NonAdFrames.Aggregate.PeakWindowedPercent2"), 3,
      1);
}

TEST_P(AdsPageLoadMetricsObserverTest, AdDensityDistributionMoments) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  page_load_metrics::mojom::FrameMetadata metadata1;
  metadata1.main_frame_rect = gfx::Rect(0, 0, 1, 100);
  metadata1.main_frame_viewport_rect = gfx::Rect(0, 0, 1, 100);
  tester_->SimulateMetadataUpdate(metadata1, main_frame);

  // Add some ad resource so that ad density metrics are recorded in the end.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     /*resource_size=*/base::KiB(10),
                     /*mime_type=*/"",
                     /*is_ad_resource=*/true);

  const int id1 = 1;
  const int id2 = 2;

  page_load_metrics::mojom::FrameMetadata metadata2;
  metadata2.main_frame_ad_rects = {{id1, gfx::Rect(0, 0, 1, 10)}};

  tester_->SimulateMetadataUpdate(metadata2, main_frame);
  AdvancePageDuration(base::Seconds(3));

  metadata2.main_frame_ad_rects = {{id2, gfx::Rect(0, 0, 1, 50)}};
  tester_->SimulateMetadataUpdate(metadata2, main_frame);
  AdvancePageDuration(base::Seconds(1));

  NavigateFrame(kNonAdUrl, main_frame);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::AdPageLoadCustomSampling4::kEntryName);
  EXPECT_EQ(1u, entries.size());

  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kAverageViewportAdDensityName,
      20);
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kVarianceViewportAdDensityName,
      /*ukm::GetExponentialBucketMin(300, 1.3)=*/248);
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kSkewnessViewportAdDensityName,
      /*ukm::GetExponentialBucketMin(std::llround(1.1547), 1.3)=*/1);
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kKurtosisViewportAdDensityName,
      /*-ukm::GetExponentialBucketMin(-std::llround(-0.666667), 1.3)=*/-1);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AverageViewportAdDensity"), 20, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest, AdCountDistributionMoments) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  page_load_metrics::mojom::FrameMetadata metadata;
  metadata.main_frame_rect = gfx::Rect(0, 0, 100, 1000);
  metadata.main_frame_viewport_rect = gfx::Rect(0, 0, 100, 1000);
  tester_->SimulateMetadataUpdate(metadata, main_frame);

  const int id1 = 1;
  const int id2 = 2;

  // Simulate 2 ads being in the viewport for 1 millisecond.
  page_load_metrics::mojom::FrameMetadata metadata2;
  metadata2.main_frame_ad_rects = {{id1, gfx::Rect(0, 0, 100, 100)},
                                   {id2, gfx::Rect(0, 200, 100, 100)}};

  tester_->SimulateMetadataUpdate(metadata2, main_frame);
  AdvancePageDuration(base::Milliseconds(1));

  // Simulate 0 ads being in the viewport for 99 milliseconds.
  page_load_metrics::mojom::FrameMetadata metadata3;
  metadata3.main_frame_ad_rects = {{id1, gfx::Rect()}, {id2, gfx::Rect()}};
  tester_->SimulateMetadataUpdate(metadata3, main_frame);
  AdvancePageDuration(base::Milliseconds(99));

  NavigateFrame(kNonAdUrl, main_frame);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::AdPageLoadCustomSampling4::kEntryName);
  EXPECT_EQ(1u, entries.size());

  // Verify that an average ad count of 0.02 was correctly recorded as 2
  // (0.02 * 100).
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kAverageViewportAdCountX100Name,
      2);
  ukm_recorder.ExpectEntryMetric(entries.front(),
                                 ukm::builders::AdPageLoadCustomSampling4::
                                     kAverageViewportAdCountX100_V2Name,
                                 0);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AverageViewportAdCountX100"), 2, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       AdCountDistributionMoments_LinearBucketed) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  page_load_metrics::mojom::FrameMetadata metadata;
  metadata.main_frame_rect = gfx::Rect(0, 0, 100, 1000);
  metadata.main_frame_viewport_rect = gfx::Rect(0, 0, 100, 1000);
  tester_->SimulateMetadataUpdate(metadata, main_frame);

  // Simulate 1 ad in the viewport for 95ms and 0 ads for 5ms (average ad count
  // = 0.95, x100 = 95).
  page_load_metrics::mojom::FrameMetadata metadata2;
  metadata2.main_frame_ad_rects = {{1, gfx::Rect(0, 0, 100, 100)}};
  tester_->SimulateMetadataUpdate(metadata2, main_frame);
  AdvancePageDuration(base::Milliseconds(95));

  page_load_metrics::mojom::FrameMetadata metadata3;
  metadata3.main_frame_ad_rects = {{1, gfx::Rect()}};
  tester_->SimulateMetadataUpdate(metadata3, main_frame);
  AdvancePageDuration(base::Milliseconds(5));

  NavigateFrame(kNonAdUrl, main_frame);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::AdPageLoadCustomSampling4::kEntryName);
  EXPECT_EQ(1u, entries.size());

  // `AverageViewportAdCountX100` is exponentially bucketed (1.15 spacing,
  // where 95 maps to 88), whereas `AverageViewportAdCountX100_V2` is linearly
  // bucketed with bucket size 10 (where 95 maps to 90).
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kAverageViewportAdCountX100Name,
      88);
  ukm_recorder.ExpectEntryMetric(entries.front(),
                                 ukm::builders::AdPageLoadCustomSampling4::
                                     kAverageViewportAdCountX100_V2Name,
                                 90);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AverageViewportAdCountX100"), 95, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest, AdCountDistributionMoments_CappedAt500) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  page_load_metrics::mojom::FrameMetadata metadata;
  metadata.main_frame_rect = gfx::Rect(0, 0, 100, 1000);
  metadata.main_frame_viewport_rect = gfx::Rect(0, 0, 100, 1000);
  tester_->SimulateMetadataUpdate(metadata, main_frame);

  // Simulate 6 ads in the viewport for 100ms (average ad count = 6.00,
  // x100 = 600, which should be capped at 500 for
  // `AverageViewportAdCountX100_V2`).
  page_load_metrics::mojom::FrameMetadata metadata2;
  metadata2.main_frame_ad_rects = {
      {1, gfx::Rect(0, 0, 100, 100)},   {2, gfx::Rect(0, 100, 100, 100)},
      {3, gfx::Rect(0, 200, 100, 100)}, {4, gfx::Rect(0, 300, 100, 100)},
      {5, gfx::Rect(0, 400, 100, 100)}, {6, gfx::Rect(0, 500, 100, 100)}};
  tester_->SimulateMetadataUpdate(metadata2, main_frame);
  AdvancePageDuration(base::Milliseconds(100));

  NavigateFrame(kNonAdUrl, main_frame);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::AdPageLoadCustomSampling4::kEntryName);
  EXPECT_EQ(1u, entries.size());

  ukm_recorder.ExpectEntryMetric(entries.front(),
                                 ukm::builders::AdPageLoadCustomSampling4::
                                     kAverageViewportAdCountX100_V2Name,
                                 500);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       AdDensityDistributionMoments_ZeroDensity) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  page_load_metrics::mojom::FrameMetadata metadata;
  metadata.main_frame_rect = gfx::Rect(0, 0, 1, 100);
  metadata.main_frame_viewport_rect = gfx::Rect(0, 0, 1, 100);
  tester_->SimulateMetadataUpdate(metadata, main_frame);

  // Main frame update (No ad/subframe rects provided)
  page_load_metrics::mojom::FrameMetadata metadata2;
  tester_->SimulateMetadataUpdate(metadata2, main_frame);

  // Omit ad bytes to explicitly verify that viewport ad density metrics are
  // recorded on pages without any ad bytes.

  // Advance time to simulate the user staying on the page with 0 ad density.
  AdvancePageDuration(base::Seconds(4));

  // Trigger metric recording.
  NavigateFrame(kNonAdUrl, main_frame);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::AdPageLoadCustomSampling4::kEntryName);
  EXPECT_EQ(1u, entries.size());

  // We expect all statistical moments to be default values since the density
  // was 0 the whole time.
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kAverageViewportAdDensityName,
      0);
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kVarianceViewportAdDensityName,
      0);
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kSkewnessViewportAdDensityName,
      0);
  ukm_recorder.ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdPageLoadCustomSampling4::kKurtosisViewportAdDensityName,
      -3);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AverageViewportAdDensity"), 0, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest, AdDensityOnPageWithoutRectUpdate) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  AdvancePageDuration(base::Seconds(1));

  NavigateFrame(kNonAdUrl, main_frame);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::AdPageLoadCustomSampling4::kEntryName);

  // The event was emitted.
  EXPECT_EQ(1u, entries.size());

  // The emitted event has no metrics recorded inside it.
  EXPECT_TRUE(entries.front()->metrics.empty());

  // The histogram is also not recorded.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("AverageViewportAdDensity"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest, TestCpuTimingMetricsWindowedActivated) {
  OverrideWithMockClock();
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add some data to the ad frame so it gets reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // Perform some updates on ad and non-ad frames. Usage 1%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  // Advance time by twelve seconds.
  AdvancePageDuration(base::Seconds(12));

  // Do some more work on the ad frame. Usage 8%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(2000));

  // Advance time by twelve more seconds.
  AdvancePageDuration(base::Seconds(12));

  // Do some more work on the ad frame. Usage 11%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));

  // Set the page activation and advance time by twelve more seconds.
  tester()->SimulateFrameReceivedUserActivation(ad_frame);
  AdvancePageDuration(base::Seconds(12));

  // Perform some updates on ad and main frames. Usage 13%/16%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));
  OnCpuTimingUpdate(main_frame, base::Milliseconds(1000));

  // Advance time by twelve more seconds.
  AdvancePageDuration(base::Seconds(12));

  // Perform some updates on ad and non-ad frames. Usage 8%/11%.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  // Navigate away and check the peak windowed cpu usage.
  NavigateFrame(kNonAdUrl, main_frame);

  // 11% is the maximum before activation for the ad frame.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.AdFrames.PerFrame.PeakWindowedPercent2"), 11, 1);

  // 16% is the maximum for all frames (including main), ignores activation.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.FullPage.PeakWindowedPercent2"), 16, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest, TestCpuTimingMetricsNoActivation) {
  OverrideWithMockClock();
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* non_ad_frame =
      CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add some data to the ad frame so it gets reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // Perform some updates on ad and non-ad frames.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));
  OnCpuTimingUpdate(non_ad_frame, base::Milliseconds(500));

  // Hide the page, and ensure we keep recording information.
  web_contents()->WasHidden();

  // Do some more work on the ad frame.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));

  // Show the page, nothing should change.
  web_contents()->WasShown();

  // Do some more work on the main frame.
  OnCpuTimingUpdate(main_frame, base::Milliseconds(500));

  // Navigate away after 4 seconds.
  AdvancePageDuration(base::Milliseconds(4000));
  NavigateFrame(kNonAdUrl, main_frame);

  // Check the cpu histograms.
  CheckTotalUsageHistogram("FullPage", 500 + 500 + 1000 + 500);
  CheckTotalUsageHistogram("NonAdFrames.Aggregate", 500 + 500);
  CheckActivatedTotalUsageHistograms(std::nullopt, std::nullopt);
  CheckTotalUsageHistogram("AdFrames.PerFrame", 500 + 1000, "Unactivated");
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.AdFrames.Aggregate.TotalUsage2"), 500 + 1000, 1);

  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kCpuTime_TotalName, 1500);
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdFrameLoad::kCpuTime_PeakWindowedPercentName,
      100 * 1500 / 30000);
  EXPECT_FALSE(test_ukm_recorder().EntryHasMetric(
      entries.front(), ukm::builders::AdFrameLoad::kCpuTime_PreActivationName));
}

TEST_P(AdsPageLoadMetricsObserverTest, TestCpuTimingMetricsOnActivation) {
  OverrideWithMockClock();
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* non_ad_frame =
      CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add some data to the ad frame so it get reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // Perform some updates on ad and non-ad frames.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1000));
  OnCpuTimingUpdate(non_ad_frame, base::Milliseconds(500));

  // Set the frame as activated after 2.5 seconds
  AdvancePageDuration(base::Milliseconds(2500));
  tester()->SimulateFrameReceivedUserActivation(ad_frame);

  // Do some more work on the main frame.
  OnCpuTimingUpdate(main_frame, base::Milliseconds(500));

  // Do some more work on the ad frame.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  // Navigate away after 4 seconds.
  AdvancePageDuration(base::Milliseconds(1500));
  NavigateFrame(kNonAdUrl, main_frame);

  // Check the cpu histograms.
  CheckTotalUsageHistogram("FullPage", 500 + 500 + 1000 + 500);
  CheckTotalUsageHistogram("NonAdFrames.Aggregate", 500 + 500);
  CheckTotalUsageHistogram("AdFrames.PerFrame", std::nullopt, "Unactivated");
  CheckActivatedTotalUsageHistograms(500 + 500, 500);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.AdFrames.Aggregate.TotalUsage2"), 1000 + 500, 1);

  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kCpuTime_TotalName, 1500);
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdFrameLoad::kCpuTime_PeakWindowedPercentName,
      100 * 1000 / 30000);
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(), ukm::builders::AdFrameLoad::kCpuTime_PreActivationName,
      1000);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       TestCpuTimingMetricsWithAdFramesAndNonAdFrameAdScripts) {
  OverrideWithMockClock();
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* non_ad_frame =
      CreateAndNavigateSubFrame(kNonAdUrl, main_frame);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add some data to the ad frame so it gets reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);

  // Ad frame performs CPU work.
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  // Non-ad subframe performs CPU work, including ad script time.
  OnCpuTimingUpdate(non_ad_frame, base::Milliseconds(300),
                    base::Milliseconds(100));

  // Main frame performs CPU work, including ad script time.
  OnCpuTimingUpdate(main_frame, base::Milliseconds(600),
                    base::Milliseconds(200));

  // Navigate away to record histograms and UKM.
  AdvancePageDuration(base::Milliseconds(4000));
  NavigateFrame(kNonAdUrl, main_frame);

  // Verify UKM AdPageLoad.
  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdPageLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  // Total ad CPU time: 500 (ad frame) + 100 (non-ad subframe) + 200 (main
  // frame) = 800ms
  EXPECT_EQ(800,
            *test_ukm_recorder().GetEntryMetric(
                entries.front(), ukm::builders::AdPageLoad::kAdCpuTimeName));
  // Non-ad frame ad CPU time: 100 + 200 = 300ms
  EXPECT_EQ(ukm::GetExponentialBucketMinForFineUserTiming(300),
            *test_ukm_recorder().GetEntryMetric(
                entries.front(),
                ukm::builders::AdPageLoad::kNonAdFrameAdCpuTimeMsName));

  // Verify new UMA histograms.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.NonAdFrames.Aggregate.AdScripts.TotalUsage"), 300,
      1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.FullPage.TotalAdsUsage"), 800, 1);

  // Verify existing frame-based UMA histograms maintain frame-based semantics.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.AdFrames.Aggregate.TotalUsage2"), 500, 1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.NonAdFrames.Aggregate.TotalUsage2"), 300 + 600, 1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.FullPage.TotalUsage2"), 500 + 300 + 600, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       TestCpuTimingMetricsWithNonAdFrameAdScriptsOnly_NoAdFrames) {
  OverrideWithMockClock();
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  // Load an ad resource in the main frame so AdPageLoad UKM is recorded.
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10),
                     /*mime_type=*/"", /*is_ad_resource=*/true);

  // Main frame performs CPU work with ad script time (no ad frames exist on
  // page).
  OnCpuTimingUpdate(main_frame, base::Milliseconds(500),
                    base::Milliseconds(250));

  // Navigate away to record histograms and UKM.
  AdvancePageDuration(base::Milliseconds(4000));
  NavigateFrame(kNonAdUrl, main_frame);

  // Verify UKM AdPageLoad.
  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdPageLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  // Total ad CPU time = 250ms (only from non-ad frame ad scripts).
  EXPECT_EQ(250,
            *test_ukm_recorder().GetEntryMetric(
                entries.front(), ukm::builders::AdPageLoad::kAdCpuTimeName));
  EXPECT_EQ(ukm::GetExponentialBucketMinForFineUserTiming(250),
            *test_ukm_recorder().GetEntryMetric(
                entries.front(),
                ukm::builders::AdPageLoad::kNonAdFrameAdCpuTimeMsName));

  // Verify new UMA histograms recorded even without ad frames.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.NonAdFrames.Aggregate.AdScripts.TotalUsage"), 250,
      1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.FullPage.TotalAdsUsage"), 250, 1);

  // Existing frame-based aggregate histograms require frames > 0, so should not
  // be recorded.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.AdFrames.Aggregate.TotalUsage2"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.NonAdFrames.Aggregate.TotalUsage2"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.FullPage.TotalUsage2"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       TestCpuTimingMetricsWithNoAdFramesAndNoAdScripts_HistogramsNotRecorded) {
  OverrideWithMockClock();
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  // Main frame performs CPU work with no ad script time.
  OnCpuTimingUpdate(main_frame, base::Milliseconds(500));

  // Navigate away.
  AdvancePageDuration(base::Milliseconds(4000));
  NavigateFrame(kNonAdUrl, main_frame);

  // Neither new nor old ad CPU histograms should be recorded.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.NonAdFrames.Aggregate.AdScripts.TotalUsage"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.FullPage.TotalAdsUsage"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.AdFrames.Aggregate.TotalUsage2"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.NonAdFrames.Aggregate.TotalUsage2"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.FullPage.TotalUsage2"), 0);
}

// Tests that creative origin status is computed as intended, i.e. as the origin
// status of the frame in the ad frame tree that has its first contentful paint
// occur first.
TEST_P(AdsPageLoadMetricsObserverTest, CreativeOriginStatus) {
  using OriginStatus = OriginStatus;

  // Each CreativeOriginTest struct lists the urls of the frames in the frame
  // tree, from main frame to leaf ad frame, along with the index of the ad
  // creative and the expected creative origin status.
  std::vector<CreativeOriginTest> test_cases = {
      {{"http://a.com", "http://a.com/disallowed.html"},
       1 /* creative_index */,
       OriginStatus::kSame},
      {{"http://a.com", "http://b.com/disallowed.html"},
       1 /* creative_index */,
       OriginStatus::kCross},
      {{"http://a.com", "http://a.com/disallowed.html", "http://b.com"},
       1 /* creative_index */,
       OriginStatus::kSame},
      {{"http://a.com", "http://a.com/disallowed.html", "http://b.com"},
       2 /* creative_index */,
       OriginStatus::kCross},
      {{"http://a.com", "http://b.com/disallowed.html", "http://a.com"},
       1 /* creative_index */,
       OriginStatus::kCross},
      {{"http://a.com", "http://b.com/disallowed.html", "http://a.com"},
       2 /* creative_index */,
       OriginStatus::kSame},
      {{"http://a.com", "http://b.com/disallowed.html", "http://a.com",
        "http://b.com"},
       1 /* creative_index */,
       OriginStatus::kCross},
      {{"http://a.com", "http://b.com/disallowed.html", "http://a.com",
        "http://b.com"},
       2 /* creative_index */,
       OriginStatus::kSame},
      {{"http://a.com", "http://b.com/disallowed.html", "http://a.com",
        "http://b.com"},
       3 /* creative_index */,
       OriginStatus::kCross},
  };

  for (const auto& creative_origin_test : test_cases) {
    TestCreativeOriginStatus(creative_origin_test);
  }
}

// Tests that creative origin status with throttling is computed as intended,
// i.e. as the origin status of the frame in the ad frame tree that has its
// first contentful paint occur first, with throttling status determined by
// whether or not at least one frame in the ad frame tree was unthrottled.
TEST_P(AdsPageLoadMetricsObserverTest, CreativeOriginStatusWithThrottling) {
  using OriginStatusWithThrottling = OriginStatusWithThrottling;

  // Each CreativeOriginTestWithThrottling struct lists the urls of the frames
  // in the frame tree, from main frame to leaf ad frame, and a corresponding
  // bool for each to denote whether that frame is throttled, along with the
  // index of the ad creative and the expected creative origin status with
  // throttling.
  std::vector<CreativeOriginTestWithThrottling> test_cases = {
      {"http://a.com",
       {"http://a.com/disallowed.html"},
       {false} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kSameAndUnthrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html"},
       {false} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kCrossAndUnthrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html"},
       {true} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html"},
       {true} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {false, false} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kSameAndUnthrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {false, false} /* throttled */,
       1 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kCrossAndUnthrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html", "http://a.com"},
       {true, true} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html", "http://a.com"},
       {true, true} /* throttled */,
       1 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html", "http://a.com"},
       {true, true} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {false, true} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kSameAndUnthrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html", "http://a.com"},
       {false, false} /* throttled */,
       0 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kCrossAndUnthrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {false, false} /* throttled */,
       0 /* creative_index */,
       false /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndUnthrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {false, true} /* throttled */,
       0 /* creative_index */,
       false /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html", "http://b.com"},
       {true, true} /* throttled */,
       0 /* creative_index */,
       false /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {false, true} /* throttled */,
       1 /* creative_index */,
       false /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndUnthrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {true, true} /* throttled */,
       1 /* creative_index */,
       false /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {true, false} /* throttled */,
       1 /* creative_index */,
       false /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html", "http://b.com"},
       {true, false} /* throttled */,
       1 /* creative_index */,
       false /* should_paint */,
       OriginStatusWithThrottling::kUnknownAndThrottled},
      {"http://a.com",
       {"http://b.com/disallowed.html", "http://a.com"},
       {true, false} /* throttled */,
       1 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kSameAndUnthrottled},
      {"http://a.com",
       {"http://a.com/disallowed.html", "http://b.com"},
       {true, false} /* throttled */,
       1 /* creative_index */,
       true /* should_paint */,
       OriginStatusWithThrottling::kCrossAndUnthrottled}};

  for (const auto& creative_origin_test : test_cases) {
    TestCreativeOriginStatusWithThrottling(creative_origin_test);
  }
}

// Tests that even when the intervention is not enabled, we still record the
// computed heavy ad types for ad frames
TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdFeatureOff_UMARecorded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {heavy_ad_intervention::features::kHeavyAdIntervention,
           heavy_ad_intervention::features::kHeavyAdInterventionWarning});
  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame_none =
      CreateAndNavigateSubFrame(kAdUrl, main_frame);
  RenderFrameHost* ad_frame_net = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester_net =
      content::RenderFrameHostTester::For(ad_frame_net);
  RenderFrameHost* ad_frame_cpu = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester_cpu =
      content::RenderFrameHostTester::For(ad_frame_cpu);
  RenderFrameHost* ad_frame_total_cpu =
      CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester_total_cpu =
      content::RenderFrameHostTester::For(ad_frame_total_cpu);

  // Load some bytes in each frame so they are considered ad iframes.
  ResourceDataUpdate(ad_frame_none, ResourceCached::kNotCached, base::KiB(1));
  ResourceDataUpdate(ad_frame_net, ResourceCached::kNotCached, base::KiB(1));
  ResourceDataUpdate(ad_frame_cpu, ResourceCached::kNotCached, base::KiB(1));
  ResourceDataUpdate(ad_frame_total_cpu, ResourceCached::kNotCached,
                     base::KiB(1));

  // Make three of the ad frames hit thresholds for heavy ads.
  ResourceDataUpdate(ad_frame_net, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes);
  OnCpuTimingUpdate(
      ad_frame_cpu,
      base::Milliseconds(heavy_ad_thresholds::kMaxPeakWindowedPercent * 30000 /
                         100));
  UseCpuTimeUnderThreshold(
      ad_frame_total_cpu, base::Milliseconds(heavy_ad_thresholds::kMaxCpuTime));

  // Check the intervention issues
  EXPECT_EQ(rfh_tester_net->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            0);
  EXPECT_EQ(rfh_tester_cpu->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            0);
  EXPECT_EQ(rfh_tester_total_cpu->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            0);

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  using HeavyAdStatus = HeavyAdStatus;
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"), 4);
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kNone, 1);
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kNetwork, 1);
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kPeakCpu, 1);
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kTotalCpu, 1);

  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.InterventionType2"), 0);

  // Histogram is not logged when no frames are unloaded.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 0);
}

// Checks re-entrancy: replaying a stashed navigation resource can trigger the
// heavy ad intervention, which synchronously destroys another in-flight
// NavigationRequest in the same frame. The resulting DidFinishNavigation
// re-enters ProcessOngoingNavigationResource for the same frame while the
// outer call is still in progress.
TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdIntervention_ReentrantNavigationFinish) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {heavy_ad_intervention::features::kHeavyAdIntervention},
      {heavy_ad_intervention::features::kHeavyAdPrivacyMitigations});

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* subframe = AppendChildFrame(main_frame);

  // Start a navigation in the subframe but don't commit it yet.
  auto nav1 = CreateNavigationSimulator(kAdUrl, subframe);
  nav1->Start();
  nav1->ReadyToCommit();

  // Start a second navigation in the same subframe to give us an in-flight
  // NavigationRequest that will be cancelled when the intervention triggers.
  auto nav2 = content::NavigationSimulator::CreateRendererInitiated(
      GURL(kAdUrl), subframe);
  nav2->Start();

  // Stash a complete primary frame resource for the subframe under `nav1` that
  // exceeds the heavy-ad network limit. It is replayed when nav1 finishes.
  ResourceDataUpdate(subframe, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // The intervention triggers synchronously during nav1's commit, canceling
  // nav2 and navigating the frame to the error page. `waiter` confirms it.
  ErrorPageWaiter waiter(web_contents());
  nav1->Commit();

  RenderFrameHost* final_ad_frame = nav1->GetFinalRenderFrameHost();
  waiter.WaitForError();

  // The stashed resource must be processed exactly once, even though the
  // intervention re-enters this code path for the same frame.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kNetwork,
      1);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 1);

  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(final_ad_frame);
  EXPECT_EQ(
      rfh_tester->GetHeavyAdIssueCount(
          content::RenderFrameHostTester::HeavyAdIssueType::kNetworkTotal),
      1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                content::RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);
}

// Verify that metrics/timing IPCs from a pending-commit (uncommitted /
// non-active) RenderFrameHost on a FrameTreeNode that already has an ad frame
// are ignored.
TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdIntervention_PendingCommitSubframeResourceUpdateIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {heavy_ad_intervention::features::kHeavyAdIntervention},
      {heavy_ad_intervention::features::kHeavyAdPrivacyMitigations});

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_subframe = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Start a cross-site navigation in that ad subframe and advance to
  // ReadyToCommit() so that a kPendingCommit RenderFrameHost exists on the same
  // FrameTreeNode.
  auto nav =
      CreateNavigationSimulator("https://another-ad-site.com/ad", ad_subframe);
  nav->Start();
  nav->ReadyToCommit();

  RenderFrameHost* pending_commit_rfh = nav->GetFinalRenderFrameHost();
  ASSERT_NE(pending_commit_rfh, ad_subframe);
  ASSERT_FALSE(pending_commit_rfh->IsActive());
  ASSERT_TRUE(pending_commit_rfh->IsInLifecycleState(
      RenderFrameHost::LifecycleState::kPendingCommit));

  // Simulate a multi-resource update targeting the pending-commit RFH.
  std::vector<mojom::ResourceDataUpdatePtr> resources;
  mojom::ResourceDataUpdatePtr resource1 = mojom::ResourceDataUpdate::New();
  resource1->received_data_length =
      heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1);
  resource1->delta_bytes = resource1->received_data_length;
  resource1->encoded_body_length = resource1->received_data_length;
  resource1->cache_type = mojom::CacheType::kNotCached;
  resource1->is_complete = true;
  resources.push_back(std::move(resource1));

  mojom::ResourceDataUpdatePtr resource2 = mojom::ResourceDataUpdate::New();
  resource2->received_data_length = base::KiB(10);
  resource2->delta_bytes = resource2->received_data_length;
  resource2->encoded_body_length = resource2->received_data_length;
  resource2->cache_type = mojom::CacheType::kNotCached;
  resource2->is_complete = true;
  resources.push_back(std::move(resource2));

  tester()->SimulateResourceDataUseUpdate(resources, pending_commit_rfh);

  // Also simulate CPU timing update targeting pending_commit_rfh.
  mojom::CpuTiming cpu_timing(
      base::Milliseconds(heavy_ad_thresholds::kMaxCpuTime + 1),
      base::TimeDelta());
  tester()->SimulateCpuTimingUpdate(cpu_timing, pending_commit_rfh);

  // Verify that the pending-commit RFH IPCs were ignored: no intervention fired
  // and no reports were sent.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_subframe));
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.InterventionType2"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 0);
}

// Updates from a speculative RenderFrameHost (a navigation that hasn't been
// asked to commit yet) must be ignored.
TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdIntervention_SpeculativeRfhUpdateIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {heavy_ad_intervention::features::kHeavyAdIntervention},
      {heavy_ad_intervention::features::kHeavyAdPrivacyMitigations});

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Defer a cross-site navigation of the ad frame at WillProcessResponse, so
  // that a speculative RenderFrameHost exists but hasn't been asked to commit.
  content::TestNavigationThrottleInserter throttle_inserter(
      web_contents(),
      base::BindRepeating([](content::NavigationThrottleRegistry& registry) {
        auto throttle = std::make_unique<TestNavigationThrottle>(registry);
        throttle->SetResponse(TestNavigationThrottle::WILL_PROCESS_RESPONSE,
                              TestNavigationThrottle::SYNCHRONOUS,
                              content::NavigationThrottle::DEFER);
        registry.AddThrottle(std::move(throttle));
      }));
  std::unique_ptr<NavigationSimulator> navigation =
      NavigationSimulator::CreateRendererInitiated(GURL(kOtherAdUrl), ad_frame);
  navigation->Start();
  navigation->SetAutoAdvance(false);
  navigation->ReadyToCommit();
  ASSERT_TRUE(navigation->IsDeferred());
  RenderFrameHost* speculative_rfh =
      navigation->GetNavigationHandle()->GetRenderFrameHost();
  ASSERT_NE(speculative_rfh, ad_frame);
  ASSERT_FALSE(speculative_rfh->IsActive());
  ASSERT_FALSE(speculative_rfh->IsInLifecycleState(
      RenderFrameHost::LifecycleState::kPendingCommit));
  content::RenderFrameDeletedObserver deleted_observer(speculative_rfh);

  // Two resources, each over the heavy ad network limit.
  std::vector<mojom::ResourceDataUpdatePtr> resources;
  for (int i = 0; i < 2; ++i) {
    mojom::ResourceDataUpdatePtr resource = mojom::ResourceDataUpdate::New();
    resource->request_id = 1000 + i;
    resource->received_data_length =
        heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1);
    resource->delta_bytes = resource->received_data_length;
    resource->encoded_body_length = resource->received_data_length;
    resource->cache_type = mojom::CacheType::kNotCached;
    resources.push_back(std::move(resource));
  }
  tester()->SimulateResourceDataUseUpdate(resources, speculative_rfh);

  EXPECT_FALSE(deleted_observer.deleted());
  EXPECT_TRUE(navigation->IsDeferred());
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.InterventionType2"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdNetworkUsage_InterventionFired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(ad_frame);

  // Load just under the threshold amount of bytes.
  ResourceDataUpdate(
      ad_frame, ResourceCached::kNotCached,
      (heavy_ad_thresholds::kMaxNetworkBytes - base::KiB(1)).AsByteSize());

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  // Verify that prior to an intervention is triggered we do not log
  // NetworkBytesAtFrameUnload.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 0);

  ErrorPageWaiter waiter(web_contents());

  // Load enough bytes to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(2));

  const char kInterventionMessage[] =
      "Ad was removed because its network usage exceeded the limit. "
      "See "
      "https://www.chromestatus.com/feature/"
      "4800491902992384?utm_source=devtools";
  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  EXPECT_EQ(kInterventionMessage, PopLastInterventionReportMessage());

  waiter.WaitForError();
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kNetwork,
      1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kNetworkTotal),
            1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);

  // Verify that unloading a heavy ad due to network usage logs the network
  // bytes to UMA.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"),
      heavy_ad_thresholds::kMaxNetworkBytes.InKiB(), 1);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 1);
}

// Test that when the page is hidden and the app enters the background, that we
// record histograms, but continue to monitor for CPU heavy ad interventions.
TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdCpuInterventionInBackground) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);
  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add some data to the ad frame so it get reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(1));

  // Use just under the peak threshold amount of CPU.
  OnCpuTimingUpdate(
      ad_frame,
      base::Milliseconds(
          heavy_ad_thresholds::kMaxPeakWindowedPercent * 30000 / 100 - 1));

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  // Verify no reporting happened prior to backgrounding.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Bytes.FullPage.Total2"), 0);

  // Background the page.
  tester()->SimulateAppEnterBackground();

  // Verify reporting happened.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Bytes.FullPage.Total2"), 1);

  // Use enough CPU to trigger the intervention.
  ErrorPageWaiter waiter(web_contents());
  AdvancePageDuration(base::Seconds(10));
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1));

  // Wait for an error page and then check there's an intervention on the frame.
  waiter.WaitForError();
  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));

  // Navigate away to trigger histograms. Check they didn't fire again.
  NavigateFrame(kNonAdUrl, main_frame);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Bytes.FullPage.Total2"), 1);
}

// Test that when the page is hidden and the app enters the background, that we
// record histograms, but continue to monitor for network heavy ad
// interventions.
TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdNetworkInterventionInBackgrounded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Load just under the threshold amount of bytes.
  ResourceDataUpdate(
      ad_frame, ResourceCached::kNotCached,
      (heavy_ad_thresholds::kMaxNetworkBytes - base::KiB(1)).AsByteSize());

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  // Verify that prior to an intervention is triggered we do not log
  // NetworkBytesAtFrameUnload.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 0);

  // Verify no reporting happened prior to backgrounding.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.FullPage.TotalUsage2"), 0);

  // Background the page.
  tester()->SimulateAppEnterBackground();

  // Verify reporting happened.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.FullPage.TotalUsage2"), 1);

  // Load enough bytes to trigger the intervention.
  ErrorPageWaiter waiter(web_contents());
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(2));

  // Wait for an error page and then check there's an intervention on the frame.
  waiter.WaitForError();
  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));

  // Navigate away to trigger histograms. Check they didn't fire again.
  NavigateFrame(kNonAdUrl, main_frame);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("Cpu.FullPage.TotalUsage2"), 1);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdNetworkUsageWithNoise_InterventionFired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  OverrideHeavyAdNoiseProvider(
      std::make_unique<MockNoiseProvider>(/*network noise=*/base::KiB(2)));
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(ad_frame);

  // Load just under the threshold amount of bytes with noise included.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.InterventionType2"), 0);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            0);

  // Histogram is not logged before the intervention is fired.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 0);

  ErrorPageWaiter waiter(web_contents());

  // Load enough bytes to meet the noised threshold criteria.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(1));

  waiter.WaitForError();
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kNetwork,
      1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kNetworkTotal),
            1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.DisallowedByBlocklist"), false, 1);

  // Verify that unloading a heavy ad due to network usage logs the bytes to
  // UMA.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"),
      heavy_ad_thresholds::kMaxNetworkBytes.InKiB(), 1);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 1);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdNetworkUsageLessThanNoisedThreshold_NotFired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  OverrideHeavyAdNoiseProvider(
      std::make_unique<MockNoiseProvider>(/*network noise=*/base::KiB(2)));
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Load network bytes that trip the heavy ad threshold without noise.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kNone, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdNetworkUsageLessThanNoisedThreshold_CpuTriggers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);
  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);

  OverrideHeavyAdNoiseProvider(
      std::make_unique<MockNoiseProvider>(base::KiB(2)));
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(ad_frame);

  // Load network bytes that trip the heavy ad threshold without noise.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.InterventionType2"), 0);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            0);

  // Verify the frame can still trip the CPU threshold.
  UseCpuTimeUnderThreshold(
      ad_frame, base::Milliseconds(heavy_ad_thresholds::kMaxCpuTime + 1));

  // Verify we did trigger the intervention and that the message matches the
  // intervention type with noise.
  const char kReportOnlyMessage[] =
      "Ad was removed because its "
      "total CPU usage exceeded the limit. "
      "See "
      "https://www.chromestatus.com/feature/"
      "4800491902992384?utm_source=devtools";
  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kTotalCpu,
      1);
  EXPECT_EQ(kReportOnlyMessage, PopLastInterventionReportMessage());
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kCpuTotal),
            1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kTotalCpu, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdTotalCpuUsage_InterventionFired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);
  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(ad_frame);

  // Add some data to the ad frame so it get reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(1));

  // Use just under the threshold amount of CPU.Needs to spread across enough
  // windows to not trigger peak threshold.
  AdvancePageDuration(base::Seconds(30));
  UseCpuTimeUnderThreshold(
      ad_frame, base::Milliseconds(heavy_ad_thresholds::kMaxCpuTime - 1));

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  AdvancePageDuration(base::Seconds(30));

  // Use enough CPU to trigger the intervention.
  ErrorPageWaiter waiter(web_contents());
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1));

  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  waiter.WaitForError();
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kTotalCpu,
      1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kCpuTotal),
            1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);
}

TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdPeakCpuUsage_InterventionFired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);
  OverrideWithMockClock();

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(ad_frame);

  // Add some data to the ad frame so it get reported.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(1));

  // Use just under the peak threshold amount of CPU.
  OnCpuTimingUpdate(
      ad_frame,
      base::Milliseconds(
          heavy_ad_thresholds::kMaxPeakWindowedPercent * 30000 / 100 - 1));

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  // Use enough CPU to trigger the intervention.
  ErrorPageWaiter waiter(web_contents());
  AdvancePageDuration(base::Seconds(10));
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(1));

  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  waiter.WaitForError();
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kPeakCpu,
      1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kCpuPeak),
            1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);

  // Verify we do not record UMA specific to network byte interventions when
  // the intervention triggers for CPU.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.NetworkBytesAtFrameUnload"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       ErrorPageNavigationReplaceNavigationEntry) {
  if (WithFencedFrames()) {
    // Fenced frames are deprecated and no longer have independent frame trees.
    return;
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  // Navigate the existing main frame.
  ASSERT_EQ(controller().GetEntryCount(), 1);
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  ASSERT_EQ(controller().GetEntryCount(), 2);

  // Create, then navigate the ad frame.
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  int ad_frame_entry_count = WithFencedFrames() ? 1 : 2;
  ASSERT_EQ(ad_frame->GetController().GetEntryCount(), ad_frame_entry_count);

  // Add enough data to trigger the intervention.
  ErrorPageWaiter waiter(web_contents());
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  waiter.WaitForError();

  EXPECT_EQ(controller().GetEntryCount(), 2);
  // After heavy ads intervention is fired, the error page navigation should
  // replace the navigation entries. So the count stays unchanged.
  EXPECT_EQ(ad_frame->GetController().GetEntryCount(), ad_frame_entry_count);
}

TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdFeatureDisabled_NotFired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {heavy_ad_intervention::features::kHeavyAdIntervention,
           heavy_ad_intervention::features::kHeavyAdInterventionWarning});

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add enough data to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     kMaxHeavyAdNetworkBytes + base::KiB(1));

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.DisallowedByBlocklist"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdWithUserGesture_NotConsideredHeavy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Give the frame a user activation before the threshold would be hit.
  tester()->SimulateFrameReceivedUserActivation(ad_frame);

  // Add enough data to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));

  // Navigate again to trigger histograms.
  NavigateFrame(kNonAdUrl, main_frame);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kNone, 1);
}

// Tests that each configurable unload policy allows the intervention to trigger
// on the correct frames.
TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdPolicyProvided) {
  struct {
    // |policy| maps to a HeavyAdUnloadPolicy.
    std::string policy;
    bool exceed_network;
    bool exceed_cpu;
    bool intervention_expected;
  } kTestCases[] = {
      {"0" /* policy */, false /* exceed_network */, false /* exceed_cpu */,
       false /* intervention_expected */},
      {"0" /* policy */, true /* exceed_network */, false /* exceed_cpu */,
       true /* intervention_expected */},
      {"0" /* policy */, false /* exceed_network */, true /* exceed_cpu */,
       false /* intervention_expected */},
      {"0" /* policy */, true /* exceed_network */, true /* exceed_cpu */,
       true /* intervention_expected */},
      {"1" /* policy */, false /* exceed_network */, false /* exceed_cpu */,
       false /* intervention_expected */},
      {"1" /* policy */, true /* exceed_network */, false /* exceed_cpu */,
       false /* intervention_expected */},
      {"1" /* policy */, false /* exceed_network */, true /* exceed_cpu */,
       true /* intervention_expected */},
      {"1" /* policy */, true /* exceed_network */, true /* exceed_cpu */,
       true /* intervention_expected */},
      {"2" /* policy */, false /* exceed_network */, false /* exceed_cpu */,
       false /* intervention_expected */},
      {"2" /* policy */, true /* exceed_network */, false /* exceed_cpu */,
       true /* intervention_expected */},
      {"2" /* policy */, false /* exceed_network */, true /* exceed_cpu */,
       true /* intervention_expected */},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(base::StringPrintf(
        "policy: %s, exceed_network: %d, exceed_cpu: %d,  "
        "intervention_expected: %d",
        test_case.policy.c_str(), test_case.exceed_network,
        test_case.exceed_cpu, test_case.intervention_expected));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        heavy_ad_intervention::features::kHeavyAdIntervention,
        {{"kUnloadPolicy", test_case.policy}});
    RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
    RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
    // Clear out any pending messages.
    HasInterventionReportsAfterFlush(ad_frame);

    ErrorPageWaiter waiter(web_contents());
    if (test_case.exceed_network) {
      ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                         heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));
    }
    if (test_case.exceed_cpu) {
      OnCpuTimingUpdate(
          ad_frame, base::Milliseconds(heavy_ad_thresholds::kMaxCpuTime + 1));
    }

    // We should either see an error page if the intervention happened, or not
    // see any reports.
    if (test_case.intervention_expected) {
      waiter.WaitForError();
    } else {
      EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));
    }

    blocklist()->ClearBlockList(base::Time::Min(), base::Time::Max());
  }
}

// Verifies when a user reloads a page with a heavy ad we log it to metrics.
TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdPageReload_MetricsRecorded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add enough data to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // Reload the page.
  NavigationSimulator::Reload(web_contents());

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.ComputedTypeWithThresholdNoise"),
      HeavyAdStatus::kNetwork, 1);
}

// Verifies when a user reloads a page we do not trigger the heavy ad
// intervention.
TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdPageReload_InterventionIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  NavigateMainFrame(kNonAdUrl);
  // Reload the page.
  NavigationSimulator::Reload(web_contents());

  RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add enough data to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));
}

TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdPageReloadPrivacyMitigationsDisabled_InterventionAllowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {heavy_ad_intervention::features::kHeavyAdIntervention},
      {heavy_ad_intervention::features::kHeavyAdPrivacyMitigations});

  NavigateMainFrame(kNonAdUrl);
  // Reload the page.
  NavigationSimulator::Reload(web_contents());

  RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add enough data to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // Verify we trigger the intervention.
  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));

  // The histogram should not be recorded when the reload logic is ignored by
  // the privacy mitigations flag.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.IgnoredByReload"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdBlocklistFull_NotFired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  // Five interventions are allowed to occur, per origin per day. Add five
  // entries to the blocklist.
  for (int i = 0; i < 5; i++)
    blocklist()->AddEntry(GURL(kNonAdUrl).GetHost(), true, 0);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add enough data to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // Verify we did not trigger the intervention.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));
}

TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdBlocklistDisabled_InterventionNotBlocked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {heavy_ad_intervention::features::kHeavyAdIntervention},
      {heavy_ad_intervention::features::kHeavyAdPrivacyMitigations});

  // Fill up the blocklist to verify the blocklist logic is correctly ignored
  // when disabled.
  for (int i = 0; i < 5; i++)
    blocklist()->AddEntry(GURL(kNonAdUrl).GetHost(), true, 0);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(ad_frame);

  // Add enough data to trigger the intervention.
  ErrorPageWaiter waiter(web_contents());
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  waiter.WaitForError();
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kNetwork,
      1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kNetworkTotal),
            1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);

  // This histogram should not be recorded when the blocklist is disabled.
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.DisallowedByBlocklist"), 0);
}

TEST_P(AdsPageLoadMetricsObserverTest, HeavyAdBlocklist_InterventionReported) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  // Five interventions are allowed to occur, per origin per day. Add four
  // entries to the blocklist.
  for (int i = 0; i < 4; i++)
    blocklist()->AddEntry(GURL(kNonAdUrl).GetHost(), true, 0);

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add enough data to trigger the intervention.
  ErrorPageWaiter waiter(web_contents());
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // Verify the intervention triggered.
  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  waiter.WaitForError();
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kNetwork,
      1);
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.DisallowedByBlocklist"), false, 1);

  // Verify the blocklist blocks the next intervention.
  ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Add enough data to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  // Verify the intervention did not occur again.
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram("HeavyAds.DisallowedByBlocklist"), true, 1);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       HeavyAdReportingOnly_ReportSentNoUnload) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {heavy_ad_intervention::features::kHeavyAdInterventionWarning},
      {heavy_ad_intervention::features::kHeavyAdIntervention});

  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(ad_frame);

  ErrorPageWaiter waiter(web_contents());

  // Load enough bytes to trigger the intervention.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));

  const char kReportOnlyMessage[] =
      "A future version of Chrome may remove this ad because its network "
      "usage exceeded the limit. "
      "See "
      "https://www.chromestatus.com/feature/"
      "4800491902992384?utm_source=devtools";

  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  EXPECT_EQ(kReportOnlyMessage, PopLastInterventionReportMessage());

  // It is not ideal to check the last loaded page here as it requires relying
  // on mojo timings after flushing the interface above. But the ordering is
  // deterministic as intervention reports and navigation use the same mojo
  // pipe.
  EXPECT_FALSE(waiter.LastPageWasErrorPage());
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kNetwork,
      1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kNetworkTotal),
            1);
  EXPECT_EQ(rfh_tester->GetHeavyAdIssueCount(
                RenderFrameHostTester::HeavyAdIssueType::kAll),
            1);
}

TEST_P(AdsPageLoadMetricsObserverTest, NoFirstContentfulPaint_NotRecorded) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Load some bytes so that the frame is recorded.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(100));

  // Navigate away and check the histogram.
  NavigateFrame(kNonAdUrl, main_frame);

  histogram_tester().ExpectTotalCount(
      "AdPaintTiming.NavigationToFirstContentfulPaint3", 0);
  histogram_tester().ExpectTotalCount(
      "AdPaintTiming.TopFrameNavigationToFirstAdFirstContentfulPaint", 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstContentfulPaint"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram(
          "AdPaintTiming."
          "TopFrameNavigationToFirstAdFirstContentfulPaintAfterDeviceAuction"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("AdPaintTiming."
                        "TopFrameNavigationToFirstAdFirstContentfulPaintAfterWi"
                        "nningDeviceAuction"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("AdPaintTiming."
                        "TopFrameNavigationToFirstAdFirstContentfulPaintAfterWi"
                        "nningDeviceAuction"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram(
          "AdPaintTiming."
          "TopFrameNavigationToFirstAdFirstContentfulPaintAfterServerAuction"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("AdPaintTiming."
                        "TopFrameNavigationToFirstAdFirstContentfulPaintAfterWi"
                        "nningServerAuction"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram(
          "AdPaintTiming."
          "TopFrameNavigationToFirstAdFirstContentfulPaintAfterNoAuction"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("AdPaintTiming."
                        "TopFrameNavigationToFirstAdFirstContentfulPaintAfter"
                        "ServerAndDeviceAuctions"),
      0);
}

TEST_P(AdsPageLoadMetricsObserverTest, FirstContentfulPaint_Recorded) {
  base::TimeTicks start = base::TimeTicks::Now();
  RenderFrameHost* main_frame =
      NavigateFrame(kNonAdUrl, web_contents()->GetPrimaryMainFrame(), start);

  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(
      kAdUrl, main_frame, start + base::Milliseconds(100));

  // Load some bytes so that the frame is recorded.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(100));

  // Set FirstContentfulPaint.
  SimulateFirstContentfulPaint(ad_frame, base::Milliseconds(100));

  // Navigate away and check the histogram.
  NavigateFrame(kNonAdUrl, main_frame);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AdPaintTiming.NavigationToFirstContentfulPaint3"), 100,
      1);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstAdFirstContentfulPaint"),
      200, 1);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstContentfulPaint"),
      200, 1);
  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdFrameLoad::kTiming_FirstContentfulPaintName, 100);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       MultipleFirstContentfulPaintsInAdWithInOrderIPCs_EarliestUsed) {
  base::TimeTicks start = base::TimeTicks::Now();

  RenderFrameHost* main_frame =
      NavigateFrame(kNonAdUrl, web_contents()->GetPrimaryMainFrame(), start);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(
      kAdUrl, main_frame, start + base::Milliseconds(100));
  RenderFrameHost* sub_frame = CreateAndNavigateSubFrame(
      kAdUrl, ad_frame, start + base::Milliseconds(200));

  // Load some bytes so that the frame is recorded.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(100));

  // Set FirstContentfulPaint for nested subframe. Assume that it paints first.
  SimulateFirstContentfulPaint(sub_frame, base::Milliseconds(90));

  // Set FirstContentfulPaint for root ad frame.
  SimulateFirstContentfulPaint(ad_frame, base::Milliseconds(300));

  // Navigate away and check the histogram.
  NavigateFrame(kNonAdUrl, main_frame);

  // The histogram value should be that of the earliest FCP recorded.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AdPaintTiming.NavigationToFirstContentfulPaint3"), 90,
      1);

  // The subframe's navigation started at time 200, and the FCP was 90, so 290
  // is expected.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstAdFirstContentfulPaint"),
      290, 1);

  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdFrameLoad::kTiming_FirstContentfulPaintName, 90);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       MultipleFirstContentfulPaintsInAdWithOutOfOrderIPCs_EarliestUsed) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  RenderFrameHost* sub_frame = CreateAndNavigateSubFrame(kAdUrl, ad_frame);

  // Load some bytes so that the frame is recorded.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(100));

  // Set FirstContentfulPaint for root ad frame.
  SimulateFirstContentfulPaint(ad_frame, base::Milliseconds(100));

  // Set FirstContentfulPaint for inner subframe. Simulate the nested
  // frame painting first but having its IPCs received second.
  SimulateFirstContentfulPaint(sub_frame, base::Milliseconds(90));

  // Navigate away and check the histogram.
  NavigateFrame(kNonAdUrl, main_frame);

  // The histogram value should be that of the earliest FCP recorded.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AdPaintTiming.NavigationToFirstContentfulPaint3"), 90,
      1);

  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdFrameLoad::kTiming_FirstContentfulPaintName, 90);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       MultipleAdFramesWithFirstContentfulPaint) {
  base::TimeTicks start = base::TimeTicks::Now();

  RenderFrameHost* main_frame =
      NavigateFrame(kNonAdUrl, web_contents()->GetPrimaryMainFrame(), start);

  // Each ad frame loads 100ms after the previous load.
  RenderFrameHost* ad_frame_at_100ms = CreateAndNavigateSubFrame(
      kAdUrl, main_frame, start + base::Milliseconds(100));
  RenderFrameHost* ad_frame_at_200ms = CreateAndNavigateSubFrame(
      kAdUrl, main_frame, start + base::Milliseconds(200));
  RenderFrameHost* ad_frame_at_300ms = CreateAndNavigateSubFrame(
      kAdUrl, main_frame, start + base::Milliseconds(300));

  // Load some bytes so that the frame is recorded.
  ResourceDataUpdate(ad_frame_at_100ms, ResourceCached::kNotCached,
                     base::KiB(100));
  ResourceDataUpdate(ad_frame_at_200ms, ResourceCached::kNotCached,
                     base::KiB(100));
  ResourceDataUpdate(ad_frame_at_300ms, ResourceCached::kNotCached,
                     base::KiB(100));

  SimulateFirstContentfulPaint(ad_frame_at_100ms,
                               base::Milliseconds(300));  // @400ms
  SimulateFirstContentfulPaint(ad_frame_at_200ms,
                               base::Milliseconds(90));  // @290ms
  SimulateFirstContentfulPaint(ad_frame_at_300ms,
                               base::Milliseconds(1290));  // @1590ms

  // Navigate away and check the histogram.
  NavigateFrame(kNonAdUrl, main_frame);

  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("AdPaintTiming.NavigationToFirstContentfulPaint3"), 3);

  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstAdFirstContentfulPaint"),
      290, 1);
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstContentfulPaint"),
      400, 1);
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstContentfulPaint"),
      290, 1);
  histogram_tester().ExpectBucketCount(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstContentfulPaint"),
      1590, 1);

  histogram_tester().ExpectTotalCount(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstContentfulPaint"),
      3);
}

TEST_P(AdsPageLoadMetricsObserverTest,
       FirstContentfulPaintNoAdRootPainted_Recorded) {
  RenderFrameHost* main_frame = NavigateMainFrame(kNonAdUrl);
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  RenderFrameHost* sub_frame = CreateAndNavigateSubFrame(kAdUrl, ad_frame);

  // Load some bytes so that the frame is recorded.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(100));

  // Set FirstContentfulPaint for nested subframe. It is the only frame painted.
  SimulateFirstContentfulPaint(sub_frame, base::Milliseconds(90));

  // Navigate away and check the histogram.
  NavigateFrame(kNonAdUrl, main_frame);

  // The histogram value should be that of the earliest FCP recorded.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AdPaintTiming.NavigationToFirstContentfulPaint3"), 90,
      1);

  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  EXPECT_EQ(1u, entries.size());
  test_ukm_recorder().ExpectEntryMetric(
      entries.front(),
      ukm::builders::AdFrameLoad::kTiming_FirstContentfulPaintName, 90);
}

// Tests of pages that are prerendered. These aren't run with fenced frames,
// which don't load in a page that is prerendering.
class AdsPageLoadMetricsObserverPrerenderTest
    : public AdsPageLoadMetricsObserverTest {
 public:
  // On the origin of `kAdUrl`, which lets that ad frame load while the page is
  // prerendering. Cross-origin frames only load once the page is activated.
  static constexpr char kPrerenderedUrl[] = "https://ads.com/prerendered";

  void SetUp() override {
    AdsPageLoadMetricsObserverTest::SetUp();
    prerender_delegate_.emplace(*web_contents());
    // A page is prerendered on behalf of a page on its own origin.
    NavigateMainFrame(kNonAdUrlSameOrigin);
  }

  void TearDown() override {
    prerender_delegate_.reset();
    AdsPageLoadMetricsObserverTest::TearDown();
  }

  // Prerenders a page and returns its main frame.
  RenderFrameHost* Prerender() {
    return content::WebContentsTester::For(web_contents())
        ->AddPrerenderAndCommitNavigation(GURL(kPrerenderedUrl));
  }

  void ActivatePrerenderedPage() {
    content::WebContentsTester::For(web_contents())
        ->ActivatePrerenderedPage(GURL(kPrerenderedUrl));
  }

 protected:
  void SetUpScopedFeatureList() override {
    // Prerendering has a memory requirement that not every bot meets.
    scoped_feature_list_.InitAndDisableFeature(
        blink::features::kPrerender2MemoryControls);
  }

 private:
  std::optional<content::test::ScopedPrerenderWebContentsDelegate>
      prerender_delegate_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         AdsPageLoadMetricsObserverPrerenderTest,
                         testing::Values(false));

// A page that is prerendered and then activated reports its ad activity from
// both before and after the activation.
TEST_P(AdsPageLoadMetricsObserverPrerenderTest, ReportedOnceActivated) {
  const size_t initial_initiator_entries =
      test_ukm_recorder()
          .GetEntriesByName(
              ukm::builders::PageLoadInitiatorForAdTagging::kEntryName)
          .size();

  RenderFrameHost* main_frame = Prerender();

  // An ad that loads while the page is prerendering.
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  // Page load initiator UKM is deferred until activation.
  EXPECT_EQ(initial_initiator_entries,
            test_ukm_recorder()
                .GetEntriesByName(
                    ukm::builders::PageLoadInitiatorForAdTagging::kEntryName)
                .size());

  ActivatePrerenderedPage();

  auto initiator_entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::PageLoadInitiatorForAdTagging::kEntryName);
  ASSERT_EQ(initial_initiator_entries + 1, initiator_entries.size());
  EXPECT_EQ(tester()->GetDelegateForCommittedLoad().GetPageUkmSourceId(),
            initiator_entries.back()->source_id);

  // An ad that loads after the activation.
  RenderFrameHost* other_ad_frame =
      CreateAndNavigateSubFrame(kOtherAdUrl, main_frame);
  ResourceDataUpdate(other_ad_frame, ResourceCached::kNotCached, base::KiB(20));
  OnCpuTimingUpdate(other_ad_frame, base::Milliseconds(300));

  // Navigate again to trigger histograms.
  NavigateMainFrame(kNonAdUrl);

  TestHistograms(
      histogram_tester(), test_ukm_recorder(),
      {{base::ByteSize(0), base::KiB(10)}, {base::ByteSize(0), base::KiB(20)}},
      /*non_ad_cached=*/base::KiB(0), /*non_ad_uncached=*/base::KiB(10));
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.AdFrames.Aggregate.TotalUsage2"), 800, 1);
}

// A page that is prerendered but never activated doesn't report anything.
TEST_P(AdsPageLoadMetricsObserverPrerenderTest, NotReportedIfNeverActivated) {
  const size_t initial_initiator_entries =
      test_ukm_recorder()
          .GetEntriesByName(
              ukm::builders::PageLoadInitiatorForAdTagging::kEntryName)
          .size();

  RenderFrameHost* main_frame = Prerender();
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  // The prerendered page goes away with its tab.
  DeleteContents();

  EXPECT_EQ(0u, histogram_tester()
                    .GetTotalCountsForPrefix("PageLoad.Clients.Ads.")
                    .size());
  EXPECT_EQ(0u, test_ukm_recorder()
                    .GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName)
                    .size());
  EXPECT_EQ(initial_initiator_entries,
            test_ukm_recorder()
                .GetEntriesByName(
                    ukm::builders::PageLoadInitiatorForAdTagging::kEntryName)
                .size());
}

// An ad frame that is deleted while the page is prerendering has its per-frame
// metrics deferred until activation, and folded into page totals when the page
// load ends without being double-counted.
TEST_P(AdsPageLoadMetricsObserverPrerenderTest,
       AdFrameDeletedDuringPrerendering) {
  RenderFrameHost* main_frame = Prerender();

  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(main_frame, ResourceCached::kNotCached, base::KiB(10));
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));
  OnCpuTimingUpdate(ad_frame, base::Milliseconds(500));

  {
    content::RenderFrameDeletedObserver observer(ad_frame);
    content::RenderFrameHostTester::For(ad_frame)->Detach();
    observer.WaitUntilDeleted();
  }

  // Nothing is reported while the page is still prerendering.
  EXPECT_EQ(0u, histogram_tester()
                    .GetTotalCountsForPrefix("PageLoad.Clients.Ads.")
                    .size());
  EXPECT_EQ(0u, test_ukm_recorder()
                    .GetEntriesByName(ukm::builders::AdFrameLoad::kEntryName)
                    .size());

  ActivatePrerenderedPage();

  // Per-frame metrics and UKM are recorded upon activation, using the
  // activation's page UKM source ID; page-level totals wait for completion.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Bytes.AdFrames.PerFrame.Total2"), 10, 1);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("FrameCounts.AdFrames.Total"), 0);
  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ(tester()->GetDelegateForCommittedLoad().GetPageUkmSourceId(),
            entries.front()->source_id);

  // Navigate away to trigger page-level histograms.
  NavigateMainFrame(kNonAdUrl);

  TestHistograms(histogram_tester(), test_ukm_recorder(),
                 {{base::ByteSize(0), base::KiB(10)}},
                 /*non_ad_cached=*/base::KiB(0),
                 /*non_ad_uncached=*/base::KiB(10));
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("Cpu.AdFrames.Aggregate.TotalUsage2"), 500, 1);
}

// Ad paint timings are not reported for prerendered pages, as they are
// measured from navigation start rather than activation.
TEST_P(AdsPageLoadMetricsObserverPrerenderTest, AdPaintTimingNotReported) {
  RenderFrameHost* main_frame = Prerender();
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(10));

  ActivatePrerenderedPage();
  SimulateFirstContentfulPaint(ad_frame, base::Milliseconds(90));

  NavigateMainFrame(kNonAdUrl);

  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("AdPaintTiming.NavigationToFirstContentfulPaint3"), 0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstContentfulPaint"),
      0);
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram(
          "AdPaintTiming.TopFrameNavigationToFirstAdFirstContentfulPaint"),
      0);
  // Non-timing metrics derived from FCP are still reported.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("FrameCounts.AdFrames.PerFrame.CreativeOriginStatus"),
      OriginStatus::kSame, 1);

  auto entries = test_ukm_recorder().GetEntriesByName(
      ukm::builders::AdFrameLoad::kEntryName);
  ASSERT_EQ(1u, entries.size());
  EXPECT_FALSE(test_ukm_recorder().EntryHasMetric(
      entries.front(),
      ukm::builders::AdFrameLoad::kTiming_FirstContentfulPaintName));
}

// Heavy ad interventions are held off while the page is prerendering and
// trigger once it is activated.
TEST_P(AdsPageLoadMetricsObserverPrerenderTest,
       HeavyAdInterventionDeferredUntilActivation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      heavy_ad_intervention::features::kHeavyAdIntervention);

  RenderFrameHost* main_frame = Prerender();
  RenderFrameHost* ad_frame = CreateAndNavigateSubFrame(kAdUrl, main_frame);

  // Exceed the network threshold while the page is still prerendering.
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached,
                     heavy_ad_thresholds::kMaxNetworkBytes + base::KiB(1));
  EXPECT_FALSE(HasInterventionReportsAfterFlush(ad_frame));
  histogram_tester().ExpectTotalCount(
      SuffixedHistogram("HeavyAds.InterventionType2"), 0);

  ActivatePrerenderedPage();

  // The next resource update after activation triggers the intervention.
  ErrorPageWaiter waiter(web_contents());
  ResourceDataUpdate(ad_frame, ResourceCached::kNotCached, base::KiB(1));
  waiter.WaitForError();
  EXPECT_TRUE(HasInterventionReportsAfterFlush(ad_frame));
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("HeavyAds.InterventionType2"), HeavyAdStatus::kNetwork,
      1);
}

// The viewport ad density is averaged over the time for which the page is
// visible, which starts when the page is activated.
TEST_P(AdsPageLoadMetricsObserverPrerenderTest,
       ViewportAdDensityMeasuredFromActivation) {
  OverrideWithMockClock();

  RenderFrameHost* main_frame = Prerender();

  mojom::FrameMetadata metadata;
  metadata.main_frame_rect = gfx::Rect(0, 0, 1, 100);
  metadata.main_frame_viewport_rect = gfx::Rect(0, 0, 1, 100);
  metadata.main_frame_ad_rects = {{1, gfx::Rect(0, 0, 1, 50)}};
  tester()->SimulateMetadataUpdate(metadata, main_frame);
  AdvancePageDuration(base::Seconds(10));

  ActivatePrerenderedPage();
  AdvancePageDuration(base::Seconds(1));

  metadata.main_frame_ad_rects = {{1, gfx::Rect(0, 0, 1, 10)}};
  tester()->SimulateMetadataUpdate(metadata, main_frame);
  AdvancePageDuration(base::Seconds(1));

  NavigateMainFrame(kNonAdUrl);

  // A density of 50% and then of 10%, for a second each.
  histogram_tester().ExpectUniqueSample(
      SuffixedHistogram("AverageViewportAdDensity"), 30, 1);
}

class AdsPageLoadMetricsObserverAdUrlInHistoryTest : public testing::Test {
 public:
  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  void SetUp() override {
    ASSERT_TRUE(history_temp_dir_.CreateUniqueTempDir());
    history_service_ =
        history::CreateHistoryService(history_temp_dir_.GetPath(), true);
  }

  void QueryAdUrlAndWaitUntilComplete(const GURL& ad_url) {
    AdsPageLoadMetricsObserver::QueryAdUrlFrequencyInHistory(
        history_service_.get(), ad_url, &history_task_tracker_,
        &etld_plus_one_history_task_tracker_);
    history::BlockUntilHistoryProcessesPendingRequests(history_service_.get());
  }

  void AddPageToHistory(const GURL& url) {
    history_service_->AddPage(url, base::Time::Now(), history::SOURCE_BROWSED);
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<history::HistoryService> history_service_;
  base::ScopedTempDir history_temp_dir_;
  base::CancelableTaskTracker history_task_tracker_;
  base::CancelableTaskTracker etld_plus_one_history_task_tracker_;
};

TEST_F(AdsPageLoadMetricsObserverAdUrlInHistoryTest,
       AdClick_HistoryQueryCount_HistoryEmpty) {
  QueryAdUrlAndWaitUntilComplete(GURL(kAdUrl));

  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/0, /*count=*/1}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>({{/*min=*/0, /*count=*/1}}));
}

TEST_F(AdsPageLoadMetricsObserverAdUrlInHistoryTest,
       AdClick_HistoryQueryCount_OnlyLastThirtyDaysHistoryQueried) {
  GURL ad_url(kAdUrl);
  history_service_->AddPage(ad_url, base::Time::Now() - base::Days(31),
                            history::SOURCE_BROWSED);
  QueryAdUrlAndWaitUntilComplete(ad_url);

  // Should return empty history since the ad was visited more than 30 days ago.
  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/0, /*count=*/1}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>({{/*min=*/0, /*count=*/1}}));
}

TEST_F(AdsPageLoadMetricsObserverAdUrlInHistoryTest,
       AdClick_HistoryQueryCount_VisitedAdUrl) {
  GURL ad_url(kAdUrl);

  AddPageToHistory(ad_url);
  QueryAdUrlAndWaitUntilComplete(ad_url);

  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));
}

TEST_F(AdsPageLoadMetricsObserverAdUrlInHistoryTest,
       AdClick_HistoryQueryCount_VisitedSameAdUrl) {
  GURL ad_url(kAdUrl);

  AddPageToHistory(ad_url);
  QueryAdUrlAndWaitUntilComplete(ad_url);

  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));

  AddPageToHistory(ad_url);
  QueryAdUrlAndWaitUntilComplete(ad_url);

  // {1,1} is from the previous histogram sample. {2,1} denotes that there is 1
  // instance where an ad domain has been visited 2 times.
  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>(
          {{/*min=*/1, /*count=*/1}, {/*min=*/2, /*count=*/1}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>(
                  {{/*min=*/1, /*count=*/1}, {/*min=*/2, /*count=*/1}}));
}

TEST_F(AdsPageLoadMetricsObserverAdUrlInHistoryTest,
       AdClick_HistoryQueryCount_VisitedDifferentAdUrlAndSameEtldPlusOne) {
  GURL ad_url("https://ads.com/ad1/disallowed.html");
  GURL other_ad_url("https://ads.com/ad2/disallowed.html");

  AddPageToHistory(ad_url);
  QueryAdUrlAndWaitUntilComplete(ad_url);

  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));

  AddPageToHistory(other_ad_url);
  QueryAdUrlAndWaitUntilComplete(other_ad_url);

  // {1,2} denotes that there are 2 instances where an ad domain has been
  // visited 1 time.
  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/1, /*count=*/2}}));
  // {1,1} is from the previous histogram sample. {2,1} denotes that there is 1
  // instance where an ad domain has been visited 2 times.
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>(
                  {{/*min=*/1, /*count=*/1}, {/*min=*/2, /*count=*/1}}));
}

TEST_F(AdsPageLoadMetricsObserverAdUrlInHistoryTest,
       AdClick_HistoryQueryCount_VisitedDifferentAdUrlAndDifferentEtldPlusOne) {
  GURL ad_url(kAdUrl);
  GURL other_ad_url(kOtherAdUrl);

  AddPageToHistory(ad_url);
  QueryAdUrlAndWaitUntilComplete(ad_url);

  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>({{/*min=*/1, /*count=*/1}}));

  AddPageToHistory(other_ad_url);
  QueryAdUrlAndWaitUntilComplete(other_ad_url);

  // {1,2} denotes that there are 2 instances where an ad domain has been
  // visited 1 time.
  EXPECT_THAT(
      histogram_tester().GetAllSamples(kAdClickHistoryQueryCountHistogramId),
      std::vector<base::Bucket>({{/*min=*/1, /*count=*/2}}));
  EXPECT_THAT(histogram_tester().GetAllSamples(
                  kAdClickEtldPlusOneHistoryQueryCountHistogramId),
              std::vector<base::Bucket>({{/*min=*/1, /*count=*/2}}));
}

}  // namespace page_load_metrics
