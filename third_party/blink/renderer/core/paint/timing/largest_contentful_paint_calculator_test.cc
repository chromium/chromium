// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/timing/largest_contentful_paint_calculator.h"

#include <cstdint>
#include <optional>
#include <string_view>

#include "base/test/scoped_feature_list.h"
#include "base/test/tracing/trace_event_analyzer.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/time/time.h"
#include "third_party/blink/renderer/core/clipboard/data_transfer.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/identifiers_factory.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_info.h"
#include "third_party/blink/renderer/core/loader/resource/video_timing.h"
#include "third_party/blink/renderer/core/page/drag_image.h"
#include "third_party/blink/renderer/core/paint/paint_flags.h"
#include "third_party/blink/renderer/core/paint/timing/effective_visual_size_result.h"
#include "third_party/blink/renderer/core/paint/timing/largest_contentful_paint_manager.h"
#include "third_party/blink/renderer/core/paint/timing/mock_paint_timing_callback_manager.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_client.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_detector.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_test_base.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_record_builder.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/traced_value.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkSurface.h"

namespace blink {

namespace {

constexpr const char kTraceCategories[] = "loading,rail,devtools.timeline";
constexpr const char kLCPCandidate[] = "largestContentfulPaint::Candidate";

class CrossOriginNullImageResourceInfo final
    : public GarbageCollected<CrossOriginNullImageResourceInfo>,
      public ImageResourceInfo {
 public:
  CrossOriginNullImageResourceInfo() = default;

  void Trace(Visitor* visitor) const override {
    ImageResourceInfo::Trace(visitor);
  }

 private:
  const KURL& Url() const override { return url_; }
  bool IsAutomaticUpgrade() const override { return false; }
  base::TimeTicks LoadResponseEnd() const override { return base::TimeTicks(); }
  base::TimeTicks LoadStart() const override { return base::TimeTicks(); }
  base::TimeTicks LoadEnd() const override { return base::TimeTicks(); }
  base::TimeTicks DiscoveryTime() const override { return base::TimeTicks(); }
  uint64_t InspectorId() const override { return 0; }
  const ResourceResponse& GetResponse() const override { return response_; }
  bool IsCacheValidator() const override { return false; }
  bool IsCorsSameOrigin(
      DoesCurrentFrameHaveSingleSecurityOrigin) const override {
    return false;
  }
  std::optional<ResourceError> GetResourceError() const override {
    return std::nullopt;
  }
  void SetDecodedSize(size_t) override {}
  void WillAddClientOrObserver() override {}
  void DidRemoveClientOrObserver() override {}
  void EmulateLoadStartedForInspector(
      ResourceFetcher*,
      const AtomicString& initiator_name) override {}
  void LoadDeferredImage(ResourceFetcher* fetcher) override {}
  const std::optional<AdProvenance>& GetAdProvenance() const override {
    return ad_provenance_;
  }
  const HashSet<String>* GetUnsupportedImageMimeTypes() const override {
    return nullptr;
  }
  std::optional<WebURLRequest::Priority> RequestPriority() const override {
    return std::nullopt;
  }

  const KURL url_;
  const ResourceResponse response_;
  std::optional<AdProvenance> ad_provenance_;
};

class WebExposedOnlyLcpClient final
    : public GarbageCollected<WebExposedOnlyLcpClient>,
      public PaintTimingClient {
 public:
  explicit WebExposedOnlyLcpClient(WindowPerformance* performance)
      : calculator_(LargestContentfulPaintCalculator::CreateForWebExposedOnly(
            performance)) {}

  Type GetType() const override { return Type::kTest; }

  OptionalPaintTimingCallback OnPaintFinished(
      const HeapVector<Member<ImageRecord>>& image_records,
      const HeapVector<Member<TextRecord>>& text_records) override {
    auto* candidates =
        MakeGarbageCollected<LargestContentfulPaintCalculator::LcpCandidates>();
    for (ImageRecord* record : image_records) {
      if (calculator_->IsEligibleForLcp(*record)) {
        candidates->MaybeUpdateCandidate(record);
      }
    }
    for (TextRecord* record : text_records) {
      if (!record->WasPreviouslyReported() &&
          calculator_->IsEligibleForLcp(*record)) {
        candidates->MaybeUpdateCandidate(record);
      }
    }

    LargestContentfulPaintCalculator::PendingCandidateData data =
        calculator_->MaybeUpdateLargestContentfulPaint(candidates);
    has_seen_metrics_callback_ |= data.metrics_callback.has_value();
    has_seen_trace_data_ |= data.web_exposed_lcp_trace_data != nullptr;
    if (data.web_exposed_lcp_entry) {
      latest_entry_ = data.web_exposed_lcp_entry;
      ++entry_count_;
    }
    return std::nullopt;
  }

  wtf_size_t EntryCount() const { return entry_count_; }
  const LargestContentfulPaint* LatestEntry() const { return latest_entry_; }
  bool HasSeenMetricsCallback() const { return has_seen_metrics_callback_; }
  bool HasSeenTraceData() const { return has_seen_trace_data_; }

  void Trace(Visitor* visitor) const override {
    PaintTimingClient::Trace(visitor);
    visitor->Trace(calculator_);
    visitor->Trace(latest_entry_);
  }

 private:
  Member<LargestContentfulPaintCalculator> calculator_;
  Member<LargestContentfulPaint> latest_entry_;
  wtf_size_t entry_count_ = 0;
  bool has_seen_metrics_callback_ = false;
  bool has_seen_trace_data_ = false;
};

}  // namespace

class LargestContentfulPaintCalculatorTest : public PaintTimingTestBase,
                                             public LcpTestSupport {
 public:
  void SetUp() override {
    PaintTimingTestBase::SetUp();

    AttachTo(GetDocument());
    trace_analyzer::Start(kTraceCategories);
  }

  LargestContentfulPaintCalculator* GetLargestContentfulPaintCalculator() {
    return PaintTiming::From(GetDocument())
        .GetLargestContentfulPaintManager()
        ->LargestContentfulPaintCalculatorForTest();
  }

 private:
  base::test::TracingEnvironment tracing_environment_;
};

TEST_F(LargestContentfulPaintCalculatorTest, SingleImage) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
  )HTML");
  SetImageContent("target", 100, 150, 1500);
  SimulateRenderingAndPresentationTime();

  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  using trace_analyzer::Query;
  Query q = Query::EventNameIs(kLCPCandidate);
  analyzer->FindEvents(q, &events);
  EXPECT_EQ(1u, events.size());
  EXPECT_EQ(kTraceCategories, events[0]->category);

  EXPECT_TRUE(events[0]->HasStringArg("frame"));

  ASSERT_TRUE(events[0]->HasDictArg("data"));
  base::DictValue arg_dict = events[0]->GetKnownArgAsDict("data");
  EXPECT_TRUE(arg_dict.FindDouble("imageLoadStart").has_value());
  EXPECT_TRUE(arg_dict.FindDouble("imageLoadEnd").has_value());
  EXPECT_TRUE(arg_dict.FindDouble("imageDiscoveryTime").has_value());
  EXPECT_FALSE(arg_dict.FindStr("requestId").has_value());

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("target"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 15000u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.8f);
}

TEST_F(LargestContentfulPaintCalculatorTest, SingleImageWithInspectorId) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
  )HTML");
  ImageResourceContent* content = SetImageContent("target", 100, 150, 1500);
  ResourceRequest request(KURL("https://example.com/target.png"));
  request.SetInspectorId(12345u);
  MakeGarbageCollected<ImageResource>(
      request, ResourceLoaderOptions(/*world_for_csp=*/nullptr), content);
  SimulateRenderingAndPresentationTime();

  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  analyzer->FindEvents(trace_analyzer::Query::EventNameIs(kLCPCandidate),
                       &events);
  ASSERT_EQ(1u, events.size());

  ASSERT_TRUE(events[0]->HasDictArg("data"));
  base::DictValue arg_dict = events[0]->GetKnownArgAsDict("data");
  std::optional<std::string_view> request_id = arg_dict.FindStr("requestId");
  ASSERT_TRUE(request_id.has_value());
  EXPECT_EQ(
      *request_id,
      IdentifiersFactory::RequestId(GetDocument().Loader(), 12345u).Utf8());
}

TEST_F(LargestContentfulPaintCalculatorTest, SingleText) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <p id='text'>This is some text</p>
  )HTML");
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("text"));
  EXPECT_GT(CurrentLcpCandidate()->size(), 0u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.0f);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, ImageLargerText) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
    <p id='text'>This text should be larger than the image!!!!</p>
  )HTML");
  SetImageContent("target", 3, 3, 100);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("text"));
  EXPECT_GT(CurrentLcpCandidate()->size(), 9u);
  // The image is still reported to metrics even though it wasn't a web-exposed
  // candidate.
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 800.0f / 9.0f);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, ImageSmallerText) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
    <p>.</p>
  )HTML");
  SetImageContent("target", 100, 200, /*bytes=*/250);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("target"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 20000u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.1f);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, LargestImageRemoved) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='large'/>
    <img id='small'/>
    <p>Larger than the second image</p>
  )HTML");
  SetImageContent("large", 100, 200, 200);
  SetImageContent("small", 3, 3, 18);
  SimulateRenderingAndPresentationTime();
  // Image is larger than the text.
  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("large"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 20000u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.08f);

  GetElementById("large")->remove();
  SimulateRenderingAndPresentationTime();
  // The LCP does not move after the image is removed.
  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->size(), 20000u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.08f);
  EXPECT_EQ(CurrentLcpCandidate()->element(), nullptr);
  EXPECT_EQ(CurrentLcpCandidate()->id(), "large");
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, LargestTextRemoved) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='medium'/>
    <p id='large'>
      This text element should be larger than than the image!\n
      These words ensure that this is the case.\n
      But the image will be larger than the other paragraph!
    </p>
    <p id='small'>.</p>
  )HTML");
  SetImageContent("medium", 10, 5, /*bytes=*/50);
  SimulateRenderingAndPresentationTime();
  // Text is larger than the image.
  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("large"));
  EXPECT_GT(CurrentLcpCandidate()->size(), 50u);

  GetElementById("large")->remove();
  SimulateRenderingAndPresentationTime();
  // The LCP should not move after removal.
  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_GT(CurrentLcpCandidate()->size(), 50u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), nullptr);
  EXPECT_EQ(CurrentLcpCandidate()->id(), "large");
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, NoPaint) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
  )HTML");
  SimulateRenderingAndPresentationTime();
  EXPECT_EQ(LcpCandidateCount(), 0u);
  EXPECT_FALSE(CurrentLcpCandidate());
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, SingleImageExcludedForEntropy) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
  )HTML");
  // 600 bytes will cause a calculated entropy of 0.032bpp, which is below the
  // 2bpp threshold.
  SetImageContent("target", 100, 150, 60);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 0u);
  EXPECT_FALSE(CurrentLcpCandidate());
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, LargerImageExcludedForEntropy) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='small'/>
    <img id='large'/>
  )HTML");
  // Smaller image has 1.6 bpp of entropy, enough to be considered for LCP.
  // Larger image has only 0.032 bpp, which is below the 2bpp threshold.
  SetImageContent("small", 3, 3, 18);
  SetImageContent("large", 100, 200, 80);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("small"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 16.0f);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       SingleImageExcludedForEntropyWhenCorsFails) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({}, {kLcpEntropyGatedOnCors});

  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
  )HTML");
  // 60 bytes at 100x150 has an entropy of 0.032 bpp (below 0.05 bpp). Because
  // the image is CORS-same-origin, the entropy check filters out the image.
  ImageResourceContent* content = SetImageContent("target", 100, 150, 60);
  content->SetImageResourceInfo(
      MakeGarbageCollected<CrossOriginNullImageResourceInfo>());
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 0u);
  EXPECT_FALSE(CurrentLcpCandidate());
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       SingleImageNotExcludedForEntropyWhenCorsFails) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kLcpEntropyGatedOnCors}, {});

  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
  )HTML");
  // 60 bytes at 100x150 has an entropy of 0.032 bpp (below 0.05 bpp),
  // but because the image is not CORS-same-origin, the entropy check is
  // bypassed.
  ImageResourceContent* content = SetImageContent("target", 100, 150, 60);
  content->SetImageResourceInfo(
      MakeGarbageCollected<CrossOriginNullImageResourceInfo>());
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("target"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 15000u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.032f);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       LargerImageNotExcludedForEntropyWhenCorsFails) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kLcpEntropyGatedOnCors}, {});

  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='small'/>
    <img id='large'/>
  )HTML");
  SetImageContent("small", 3, 3, 18);
  ImageResourceContent* large_content = SetImageContent("large", 100, 200, 80);
  large_content->SetImageResourceInfo(
      MakeGarbageCollected<CrossOriginNullImageResourceInfo>());
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("large"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 20000u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.032f);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, DataUrlImageExcludedForEntropy) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kLcpEntropyGatedOnCors}, {});

  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target' width=100 height=150/>
  )HTML");
  KURL data_url(
      "data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' width='100' "
      "height='150'></svg>");
  ResourceRequest request(data_url);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(request));
  ImageResourceContent* content =
      ImageResourceContent::Fetch(fetch_params, GetDocument().Fetcher());
  ASSERT_TRUE(content);
  EXPECT_TRUE(content->IsCorsSameOrigin());

  To<HTMLImageElement>(GetElementById("target"))->SetImageForTest(content);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 0u);
  EXPECT_FALSE(CurrentLcpCandidate());
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       ViewportCoveringImageExcludedEvenWhenCorsFails) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kLcpEntropyGatedOnCors}, {});

  SetMainFrameBodyContent(R"HTML(
    <style>body {margin: 0px;}</style>
    <img id='target'/>
  )HTML");
  ImageResourceContent* content = SetImageContent("target", 3000, 3000, 60);
  content->SetImageResourceInfo(
      MakeGarbageCollected<CrossOriginNullImageResourceInfo>());
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 0u);
  EXPECT_FALSE(CurrentLcpCandidate());
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       LowEntropyImageNotExcludedAtLowerThreshold) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='small'/>
    <img id='large'/>
  )HTML");
  // Smaller image has 16 bpp of entropy, enough to be considered for LCP.
  // Larger image has 0.32 bpp, which is now above the 0.05 bpp threshold.
  SetImageContent("small", 3, 3, 18);
  SetImageContent("large", 100, 200, 800);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("large"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 20000u);
  EXPECT_FLOAT_EQ(LcpDetailsForReporting().image_bpp, 0.32f);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, LargestPendingImage) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='small' width=3 height=3 />
    <img id='large' width=100 height=300 />
  )HTML");
  // Smaller image has 16 bpp of entropy, enough to be considered for LCP.
  // Larger image has 0.32 bpp, which is now above the 0.05 bpp threshold.
  SetImageContent("small", 3, 3, 18);
  SetImageContent("large", 100, 300, 800, ImageStatus::kPending);
  SimulateRenderingAndPresentationTime();

  // The smaller image, which is the largest presented image, should be reported
  // to performance timeline, but the UKM value should correspond to the pending
  // image.
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 30000u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_time, 0u);
  EXPECT_EQ(LcpDetailsForReporting().merged_unclamped_paint_time,
            base::TimeTicks());
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, RemoveLargestPendingImage) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='small' width=3 height=3 />
    <img id='large' width=100 height=300 />
  )HTML");
  // Smaller image has 16 bpp of entropy, enough to be considered for LCP.
  // Larger image has 0.32 bpp, which is now above the 0.05 bpp threshold.
  SetImageContent("small", 3, 3, 18);
  SetImageContent("large", 100, 300, 800, ImageStatus::kPending);
  SimulateRenderingAndPresentationTime();
  auto initial_presentation_time = base::TimeTicks::Now();

  // The smaller image, which is the largest presented image, should be reported
  // to performance timeline, but the UKM value should correspond to the pending
  // image.
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 30000u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_time, 0u);
  EXPECT_EQ(LcpDetailsForReporting().merged_unclamped_paint_time,
            base::TimeTicks());

  AdvanceClock(base::Milliseconds(100));

  // Now remove the largest pending image. This should fall back to the largest
  // painted image, but it relies on another contentful paint to trigger the
  // LCP candidate update.
  GetElementById("large")->remove();
  GetLargestContentfulPaintCalculator()->MaybeFlushMetricsCandidates();
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 9u);
  EXPECT_GT(LcpDetailsForReporting().image_paint_time, 0u);
  EXPECT_EQ(LcpDetailsForReporting().merged_unclamped_paint_time,
            initial_presentation_time);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       RemoveLargestPendingPseudoElementBackgroundImage) {
  AddImageToMemoryCache("https://example.com/test.png", 100, 300, 800,
                        ImageStatus::kPending);

  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <style>
      #large::before {
        content: "";
        display: block;
        width: 100px;
        height: 300px;
        background-image: url('https://example.com/test.png');
      }
    </style>
    <div><img id='small' width=3 height=3 /></div>
    <div id='large'></div>
  )HTML");
  SetImageContent("small", 3, 3, 18);
  SimulateRenderingAndPresentationTime();
  auto initial_presentation_time = base::TimeTicks::Now();

  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 30000u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_time, 0u);
  EXPECT_EQ(LcpDetailsForReporting().merged_unclamped_paint_time,
            base::TimeTicks());

  AdvanceClock(base::Milliseconds(100));

  GetElementById("large")->remove();
  GetLargestContentfulPaintCalculator()->MaybeFlushMetricsCandidates();
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 9u);
  EXPECT_GT(LcpDetailsForReporting().image_paint_time, 0u);
  EXPECT_EQ(LcpDetailsForReporting().merged_unclamped_paint_time,
            initial_presentation_time);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, MulitiplePendingImages) {
  // TODO(crbug.com/466437443): The divs are necessary here to make the images
  // layout vertically since otherwise the (union of the) spaces between images
  // count as text and will be considered an LCP candidate, which we want to
  // avoid in this test. Further complicating this is that the whitespace text
  // lays out differently on Mac and other platforms: on Mac the whitespace text
  // has width 1 and on other platforms it has width 0, which means the text
  // inconsistently counts as an LCP candidate. Excluding whitespace-only text
  // nodes would fix this.
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <div><img id='small' width=3 height=3 /></div>
    <div><img id='large' width=100 height=100 /></div>
    <div><img id='largest' width=150 height=200 /></div>
  )HTML");
  // Smaller image has 16 bpp of entropy, enough to be considered for LCP.
  // Larger image has 0.32 bpp, which is now above the 0.05 bpp threshold.
  SetImageContent("small", 3, 3, 18);
  SetImageContent("large", 100, 100, 800, ImageStatus::kPending);
  SetImageContent("largest", 150, 200, 800, ImageStatus::kPending);
  SimulateRenderingAndPresentationTime();
  auto initial_presentation_time = base::TimeTicks::Now();

  // The smaller image, which is the largest presented image, should be reported
  // to performance timeline, but the UKM value should correspond to the pending
  // image.
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 30000u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_time, 0u);
  EXPECT_EQ(LcpDetailsForReporting().merged_unclamped_paint_time,
            base::TimeTicks());

  AdvanceClock(base::Milliseconds(100));

  // Now remove the largest pending image. After triggering a candidate update,
  // this should fall back to the largest painted image, not the next largest
  // pending image, which isn't supported.
  GetElementById("largest")->remove();
  GetLargestContentfulPaintCalculator()->MaybeFlushMetricsCandidates();
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 9u);
  EXPECT_GT(LcpDetailsForReporting().image_paint_time, 0u);
  EXPECT_EQ(LcpDetailsForReporting().merged_unclamped_paint_time,
            initial_presentation_time);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, ClipboardPaintIgnored) {
  auto* client = MakeGarbageCollected<PaintTimingRecordObserverClient>();
  GetPaintTiming().AddClient(client);
  SetMainFrameBodyContent(R"HTML(
    <div id='capture'><img id='image' width=100 height=300 /></div>
  )HTML");
  SetImageContent("image", 100, 300, 800);

  // Capturing the node before its first screen paint must not record it as
  // painted content.
  auto image = DataTransfer::NodeImageForClipboard(GetFrame(),
                                                   *GetElementById("capture"));
  ASSERT_TRUE(image);
  EXPECT_EQ(client->ImageFirstPaintCount(), 0u);
  EXPECT_EQ(client->PaintedImageRecordCount(), 0u);

  // The capture must not prevent the subsequent normal paint from being timed.
  SimulateRenderingAndPresentationTime();
  EXPECT_EQ(client->ImageFirstPaintCount(), 1u);
  EXPECT_EQ(client->PaintedImageRecordCount(), 1u);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, OutOfLifecyclePaintsIgnored) {
  auto* client = MakeGarbageCollected<PaintTimingRecordObserverClient>();
  GetPaintTiming().AddClient(client);

  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='large' width=100 height=300 />
  )HTML");

  SetImageContent("large", 100, 300, 800);

  // Paint outside of the normal lifecycle. This should be ignored by
  // paint timing.
  PaintRecordBuilder builder;
  GetFrameView().PaintOutsideOfLifecycle(builder.Context(), PaintFlag::kNoFlag,
                                         CullRect::Infinite());
  EXPECT_EQ(client->ImageFirstPaintCount(), 0u);
  EXPECT_EQ(client->PaintedImageRecordCount(), 0u);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       UpscaledClippedImageTruncatedToZeroSize) {
  auto* client = MakeGarbageCollected<PaintTimingRecordObserverClient>();
  GetPaintTiming().AddClient(client);

  // 1x1 intrinsic image rendered at 200x200 inside a 10x10 overflow-clipped
  // container: visible area (100) * natural area (1) / client area (40000) =
  // 0.0025, which truncates to effective visual size 0.
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <div style="overflow: hidden; width: 10px; height: 10px;">
      <img id="target" width="200" height="200" />
    </div>
  )HTML");
  ImageResourceContent* content = SetImageContent("target", 1, 1, 100);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(client->ImageFirstPaintCount(), 0u);
  EXPECT_EQ(client->PaintedImageRecordCount(), 0u);
  EXPECT_EQ(LcpCandidateCount(), 0u);
  EXPECT_FALSE(CurrentLcpCandidate());
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 0u);

  EffectiveVisualSizeResult truncated_result =
      LargestContentfulPaintCalculator::ComputeEffectiveVisualSize(
          *content, gfx::RectF(0, 0, 10, 10), gfx::RectF(0, 0, 200, 200),
          gfx::Size(1, 1), /*viewport_area=*/480000u,
          LargestContentfulPaintCalculator::IsDocumentBackground(false));
  EXPECT_EQ(truncated_result.size, 0u);
  EXPECT_EQ(truncated_result.entropy, 0.0);
  EXPECT_FALSE(truncated_result.is_viewport_covered);

  EffectiveVisualSizeResult empty_rect_result =
      LargestContentfulPaintCalculator::ComputeEffectiveVisualSize(
          *content, gfx::RectF(), gfx::RectF(0, 0, 200, 200),
          gfx::Size(200, 200), /*viewport_area=*/480000u,
          LargestContentfulPaintCalculator::IsDocumentBackground(false));
  EXPECT_EQ(empty_rect_result.size, 0u);
  EXPECT_EQ(empty_rect_result.entropy, 0.0);
  EXPECT_FALSE(empty_rect_result.is_viewport_covered);

  EffectiveVisualSizeResult document_background_result =
      LargestContentfulPaintCalculator::ComputeEffectiveVisualSize(
          *content, gfx::RectF(0, 0, 10, 10), gfx::RectF(0, 0, 200, 200),
          gfx::Size(1, 1), /*viewport_area=*/480000u,
          LargestContentfulPaintCalculator::IsDocumentBackground(true));
  EXPECT_EQ(document_background_result.size, 100u);
  EXPECT_TRUE(document_background_result.is_viewport_covered);
  EXPECT_TRUE(document_background_result.is_document_background);

  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       ImageContentReplacedAndGCedBetweenPaintAndPresentation) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target' width=100 height=150 />
  )HTML");
  WeakPersistent<ImageResourceContent> content =
      SetImageContent("target", 100, 150, 1500);
  ASSERT_TRUE(content);

  SimulateRendering();
  EXPECT_EQ(LcpCandidateCount(), 0u);

  // Replace the image content and run GC before presentation feedback arrives.
  // Because LCP candidates are evaluated at paint time, `content` can be
  // collected while the pending entry is still emitted at presentation time.
  SetImageContent("target", 10, 10, 100);
  test::RunPendingTasks();
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(content);

  SimulatePresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->size(), 15000u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 15000u);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest, InputBetweenPaintAndPresentation) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='small'/>
    <img id='target'/>
  )HTML");
  SetImageContent("small", 3, 3, 18);
  SimulateRenderingAndPresentationTime();
  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("small"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 9u);

  SetImageContent("target", 100, 150, 1500);
  SimulateRendering();
  EXPECT_EQ(LcpCandidateCount(), 1u);

  // Input arriving after paint but before the frame's presentation time should
  // prevent the candidate from being emitted or overwriting the previous
  // metrics candidate.
  SimulateKeyDown();
  SimulatePresentationTime();

  EXPECT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), GetElementById("small"));
  EXPECT_EQ(CurrentLcpCandidate()->size(), 9u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 9u);
  trace_analyzer::Stop();
}

TEST_F(LargestContentfulPaintCalculatorTest,
       NodeRemovedAndGCdBetweenPaintAndPresentation) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
  )HTML");
  SetImageContent("target", 100, 150, 1500);
  SimulateRendering();
  EXPECT_EQ(LcpCandidateCount(), 0u);

  GetElementById("target")->remove();
  ThreadState::Current()->CollectAllGarbageForTesting();

  SimulatePresentationTime();

  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  using trace_analyzer::Query;
  Query q = Query::EventNameIs(kLCPCandidate);
  analyzer->FindEvents(q, &events);
  EXPECT_EQ(1u, events.size());

  ASSERT_EQ(LcpCandidateCount(), 1u);
  EXPECT_EQ(CurrentLcpCandidate()->element(), nullptr);
  EXPECT_EQ(CurrentLcpCandidate()->id(), "target");
  EXPECT_EQ(CurrentLcpCandidate()->size(), 15000u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 15000u);
}

TEST_F(
    LargestContentfulPaintCalculatorTest,
    NodeRemovedAndGCdBetweenPaintAndPresentation_EvaluateAtPresentationTime) {
  ScopedEvaluateLcpCandidatesAtPaintTimeForTest enabled(false);
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <img id='target'/>
  )HTML");
  SetImageContent("target", 100, 150, 1500);
  SimulateRendering();
  EXPECT_EQ(LcpCandidateCount(), 0u);

  GetElementById("target")->remove();
  ThreadState::Current()->CollectAllGarbageForTesting();

  SimulatePresentationTime();

  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  using trace_analyzer::Query;
  Query q = Query::EventNameIs(kLCPCandidate);
  analyzer->FindEvents(q, &events);
  EXPECT_EQ(0u, events.size());

  EXPECT_EQ(LcpCandidateCount(), 0u);
  EXPECT_EQ(LcpDetailsForReporting().image_paint_size, 0u);
}

TEST_F(LargestContentfulPaintCalculatorTest,
       WithoutDelegateTracksWebExposedCandidatesOnly) {
  auto* performance =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  auto* client = MakeGarbageCollected<WebExposedOnlyLcpClient>(performance);
  GetPaintTiming().AddClient(client);

  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <div><img id='small'/></div>
    <div><img id='low_entropy'/></div>
    <div><img id='medium'/></div>
    <div><img id='large'/></div>
    <p id='text' style='display: none;'>
      This text should be larger than the small and medium images!
    </p>
  )HTML");
  SetImageContent("small", 3, 3, 18);
  SetImageContent("low_entropy", 200, 200, 60);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(client->EntryCount(), 1u);
  ASSERT_TRUE(client->LatestEntry());
  EXPECT_EQ(client->LatestEntry()->element(), GetElementById("small"));
  EXPECT_EQ(client->LatestEntry()->size(), 9u);
  EXPECT_FALSE(client->LatestEntry()->IsReadyForReporting());
  EXPECT_FALSE(client->HasSeenMetricsCallback());
  EXPECT_FALSE(client->HasSeenTraceData());

  // A larger text paint replaces the image candidate.
  GetElementById("text")->removeAttribute(html_names::kStyleAttr);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(client->EntryCount(), 2u);
  EXPECT_EQ(client->LatestEntry()->element(), GetElementById("text"));
  const uint64_t text_size = client->LatestEntry()->size();
  ASSERT_GT(text_size, 16u);
  EXPECT_FALSE(client->HasSeenMetricsCallback());
  EXPECT_FALSE(client->HasSeenTraceData());

  // An image larger than the previous image, yet smaller than the current text
  // candidate, updates neither the web-exposed entry nor metrics/trace output.
  SetImageContent("medium", 4, 4, 100);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(client->EntryCount(), 2u);
  EXPECT_FALSE(client->HasSeenMetricsCallback());
  EXPECT_FALSE(client->HasSeenTraceData());

  // Continues tracking after input removes the document's LCP manager.
  SimulateKeyDown();
  SetImageContent("large", 200, 200, 2000);
  SimulateRenderingAndPresentationTime();

  EXPECT_EQ(client->EntryCount(), 3u);
  EXPECT_EQ(client->LatestEntry()->element(), GetElementById("large"));
  EXPECT_EQ(client->LatestEntry()->size(), 40000u);
  EXPECT_FALSE(client->HasSeenMetricsCallback());
  EXPECT_FALSE(client->HasSeenTraceData());
  EXPECT_EQ(LcpCandidateCount(), 2u);

  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  analyzer->FindEvents(trace_analyzer::Query::EventNameIs(kLCPCandidate),
                       &events);
  EXPECT_EQ(events.size(), 2u);
}

TEST_F(LargestContentfulPaintCalculatorTest,
       WithoutDelegateUsesHardNavigationVideoEntropyRule) {
  SetMainFrameBodyContent(R"HTML(
    <!DOCTYPE html>
    <div id='target' style='width: 100px; height: 100px;'></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetLayoutObject());

  auto* video_timing = MakeGarbageCollected<VideoTiming>();
  video_timing->SetIsCorsSameOrigin(true);
  video_timing->SetFirstVideoFrameTime(base::TimeTicks::Now());
  EffectiveVisualSizeResult size_result;
  size_result.size = 10000u;
  size_result.is_min_entropy_met = false;
  auto* record = MakeGarbageCollected<ImageRecord>(
      target, target->GetLayoutObject(), video_timing,
      gfx::Rect(0, 0, 100, 100), gfx::RectF(0, 0, 100, 100),
      MediaRecordIdHash{}, size_result);

  auto* calculator = LargestContentfulPaintCalculator::CreateForWebExposedOnly(
      DOMWindowPerformance::performance(*GetDocument().domWindow()));
  {
    ScopedEntropyIgnoredForFirstVideoFrameLCPForTest disabled(false);
    EXPECT_FALSE(calculator->IsEligibleForLcp(*record));
  }
  {
    ScopedEntropyIgnoredForFirstVideoFrameLCPForTest enabled(true);
    EXPECT_TRUE(calculator->IsEligibleForLcp(*record));
  }
  trace_analyzer::Stop();
}
}  // namespace blink
