// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/timing/container_timing.h"

#include "base/timer/lap_timer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/perf/perf_result_reporter.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/paint/timing/container_timing_test_utils.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

namespace {

constexpr int kLaps = 1000;
constexpr int kWarmupLaps = 5;
constexpr char kMetricRunsPerSecond[] = "runs_per_second";

perf_test::PerfResultReporter SetUpReporter(const std::string& story) {
  perf_test::PerfResultReporter reporter("ContainerTimingPerfTest.", story);
  reporter.RegisterImportantMetric(kMetricRunsPerSecond, "runs/s");
  return reporter;
}

// Generates a structure of nested DOM elements interleaving container timing
// roots and content nodes. The container_depth sets how many nested container
// timing roots are created. Then, non_container_depth is the depth of the
// content elements each root has nested inside.
//
// Each root will be attached to the deepest content element of the parent root.
//
// For container_depth=2, non_container_depth=3:
//   <ct_root_1 containertiming="ct_1">
//     <content_1_1>
//       <content_1_2>
//         <content_1_3>
//           <ct_root_2 containertiming="ct_2">
//             <content_2_1>
//               <content_2_2>
//                 <content_2_3/>  ...
String GenerateNestedHTML(size_t container_depth, size_t non_container_depth) {
  StringBuilder html;
  for (size_t ct_root_index = 1; ct_root_index <= container_depth;
       ++ct_root_index) {
    FormatTo(html, "<div id='ct_root_{}' containertiming='ct_{}'>",
             ct_root_index, ct_root_index);
    for (size_t content_index = 1; content_index <= non_container_depth;
         ++content_index) {
      // Give the innermost leaf content element a CSS background image so that
      // IsImageType() returns true and marked_nodes_ is populated by the
      // pre-paint tracker. Without this, GetContainerRootFor() always
      // misses and the PrePaint benchmark never exercises the fast path.
      if (ct_root_index == container_depth &&
          content_index == non_container_depth) {
        FormatTo(html,
                 "<div id='content_{}_{}' "
                 "style='background-image:linear-gradient(red,red)'>",
                 ct_root_index, content_index);
      } else {
        FormatTo(html, "<div id='content_{}_{}'>", ct_root_index,
                 content_index);
      }
    }
  }
  for (size_t i = 0; i < container_depth; ++i) {
    for (size_t j = 0; j < non_container_depth; ++j) {
      html.Append("</div>");  // content node
    }
    html.Append("</div>");  // ct_root
  }
  return html.ReleaseString();
}

// A container timing root holding `image_count` <img> elements. Real <img>s,
// unlike the nested generator's CSS background images, so the pre-paint walk
// records actual image-generating nodes.
String GenerateImagesHTML(size_t image_count) {
  StringBuilder html;
  html.Append("<div id='ct_root' containertiming='ct'>");
  for (size_t i = 1; i <= image_count; ++i) {
    FormatTo(html, "<img id='image_{}' style='width:10px;height:10px'>", i);
  }
  html.Append("</div>");
  return html.ReleaseString();
}

// Per-image attribution: each lap paints a different image, where the depth
// benchmarks repeat one element. No resources are loaded; the load
// notification is a single attribute check.
void RunImageAttributionBenchmark(const std::string& story,
                                  size_t image_count) {
  ScopedContainerTimingForTest scoped_feature(true);
  auto page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& document = page->GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(
      GenerateImagesHTML(image_count));
  // Populate the tracker.
  page->GetFrameView().UpdateAllLifecyclePhasesForTest();

  ContainerTiming& container_timing =
      ContainerTiming::From(*document.domWindow());

  HeapVector<Member<Element>> images;
  images.ReserveInitialCapacity(static_cast<wtf_size_t>(image_count));
  for (size_t i = 1; i <= image_count; ++i) {
    Element* image =
        document.getElementById(AtomicString(Format("image_{}", i)));
    ASSERT_TRUE(image);
    images.push_back(image);
  }

  // Fail rather than time empty calls if the images were not attributed.
  auto* performance = DOMWindowPerformance::performance(*document.domWindow());
  SimulateContainerTimingPaint(container_timing, images.front(),
                               gfx::RectF(0, 0, 10, 10));
  SimulateContainerTimingPresentation(
      container_timing, performance->NavigationId().web_exposed_id);
  ASSERT_FALSE(
      performance->getBufferedEntriesByType(AtomicString("container")).empty());

  base::LapTimer timer(kWarmupLaps, base::TimeDelta(), kLaps);
  for (int i = 0; i < kLaps + kWarmupLaps; ++i) {
    Element* image = images[static_cast<wtf_size_t>(i) % images.size()];
    SimulateContainerTimingPaint(
        container_timing, image,
        gfx::RectF((i % 1000) * 10, (i / 1000) * 10, 10, 10));
    timer.NextLap();
  }

  auto reporter = SetUpReporter(story);
  reporter.AddResult(kMetricRunsPerSecond, timer.LapsPerSecond());
}

// Paint benchmark exercising the pre-paint tracker fast path.
//
// `same_rect`: when true, every lap paints the same rect; after the first
// paint, MaybeUpdateLastNewPaintedArea early-returns (Contains == true), so
// the loop measures traversal/lookup cost without cc::Region accumulation.
// When false, each lap paints a unique rect — the region grows and Region
// operations dominate the lap cost.
void RunPaintBenchmark(const std::string& story_base,
                       size_t container_timing_depth,
                       size_t non_container_depth,
                       bool same_rect = false) {
  ScopedContainerTimingForTest scoped_feature(true);
  auto page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& document = page->GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(
      GenerateNestedHTML(container_timing_depth, non_container_depth));
  // Run the full lifecycle so the real pre-paint walk populates the tracker
  // and clears the ContainerTimingChanged staleness bits set during HTML
  // parsing.
  page->GetFrameView().UpdateAllLifecyclePhasesForTest();

  ContainerTiming& container_timing =
      ContainerTiming::From(*document.domWindow());

  AtomicString content_id(
      Format("content_{}_{}", container_timing_depth, non_container_depth));
  Element* content = document.getElementById(content_id);
  ASSERT_TRUE(content);

  base::LapTimer timer(kWarmupLaps, base::TimeDelta(), kLaps);

  for (int i = 0; i < kLaps + kWarmupLaps; ++i) {
    gfx::RectF rect =
        same_rect ? gfx::RectF(0, 0, 10, 10)
                  : gfx::RectF((i % 1000) * 10, (i / 1000) * 10, 10, 10);
    SimulateContainerTimingPaint(container_timing, content, rect);
    timer.NextLap();
  }

  std::string story = story_base;
  if (same_rect) {
    story += "_same_rect";
  }
  auto reporter = SetUpReporter(story);
  reporter.AddResult(kMetricRunsPerSecond, timer.LapsPerSecond());
}

// Cache-invalidation benchmark: every lap changes one root's identifier, which
// drops that root's Record so the next paint has to recreate it.
void RunInvalidationCycleBenchmark(const std::string& story_base,
                                   size_t container_timing_depth,
                                   size_t non_container_timing_depth,
                                   size_t changing_ct_root) {
  ScopedContainerTimingForTest scoped_feature(true);
  auto page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& document = page->GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(
      GenerateNestedHTML(container_timing_depth, non_container_timing_depth));
  page->GetFrameView().UpdateAllLifecyclePhasesForTest();

  ContainerTiming& container_timing =
      ContainerTiming::From(*document.domWindow());
  AtomicString ct_root_id(Format("ct_root_{}", changing_ct_root));
  Element* ct_root = document.getElementById(ct_root_id);
  AtomicString content_id(Format("content_{}_{}", container_timing_depth,
                                 non_container_timing_depth));
  Element* content = document.getElementById(content_id);
  ASSERT_TRUE(ct_root);
  ASSERT_TRUE(content);

  // Precompute the two identifiers so the measured loop doesn't allocate and
  // atomize a new string every lap. Alternating between them guarantees the
  // value actually changes each lap.
  const AtomicString value_even("new_value0");
  const AtomicString value_odd("new_value1");

  base::LapTimer timer(kWarmupLaps, base::TimeDelta(), kLaps);

  for (int i = 0; i < kLaps + kWarmupLaps; ++i) {
    // Change the attribute value. The tracker entry still points to the same
    // element (which retains the containertiming attribute with a new value);
    // the FastHasAttribute guard in OnElementPainted passes and the paint
    // proceeds normally via the tracker path.
    ct_root->setAttribute(html_names::kContainertimingAttr,
                          (i % 2) ? value_odd : value_even);

    gfx::RectF rect((i % 1000) * 10, (i / 1000) * 10, 10, 10);
    SimulateContainerTimingPaint(container_timing, content, rect);
    timer.NextLap();
  }

  std::string story = "invalidation_cycle_" + story_base;
  auto reporter = SetUpReporter(story);
  reporter.AddResult(kMetricRunsPerSecond, timer.LapsPerSecond());
}

// Paint-time check: how fast ContributesToContainerTiming() decides whether a
// paint of the innermost content is queued. `stopped` paints every root and
// then simulates an input, so no root in the chain is recording.
void RunPaintTimeCheckBenchmark(const std::string& story_base,
                                size_t container_timing_depth,
                                bool stopped) {
  constexpr int kChecksPerLap = 1000;
  ScopedContainerTimingForTest scoped_feature(true);
  auto page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& document = page->GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(
      GenerateNestedHTML(container_timing_depth, 1));
  page->GetFrameView().UpdateAllLifecyclePhasesForTest();

  ContainerTiming& container_timing =
      ContainerTiming::From(*document.domWindow());
  Element* content = document.getElementById(
      AtomicString(Format("content_{}_1", container_timing_depth)));
  ASSERT_TRUE(content);
  SimulateContainerTimingPaint(container_timing, content,
                               gfx::RectF(0, 0, 10, 10));
  ASSERT_TRUE(ContainerTiming::ContributesToContainerTiming(content));
  if (stopped) {
    container_timing.OnInputOrScroll();
    ASSERT_FALSE(ContainerTiming::ContributesToContainerTiming(content));
  }

  int contributing = 0;
  base::LapTimer timer(kWarmupLaps, base::TimeDelta(), kLaps);
  for (int i = 0; i < kLaps + kWarmupLaps; ++i) {
    for (int j = 0; j < kChecksPerLap; ++j) {
      contributing += ContainerTiming::ContributesToContainerTiming(content);
    }
    timer.NextLap();
  }
  EXPECT_EQ(stopped ? 0 : (kLaps + kWarmupLaps) * kChecksPerLap, contributing);

  auto reporter = SetUpReporter(Format("paint_time_check_{}_{}", story_base,
                                       stopped ? "stopped" : "recording")
                                    .Utf8());
  reporter.AddResult(kMetricRunsPerSecond, timer.LapsPerSecond());
}

}  // namespace

class ContainerTimingPerfTest : public ::testing::Test {};

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth10_1) {
  RunPaintBenchmark("depth_10_1", 10, 1);
}

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth10_1_SameRect) {
  RunPaintBenchmark("depth_10_1", 10, 1, /*same_rect=*/true);
}

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth10_100) {
  RunPaintBenchmark("depth_10_100", 10, 100);
}

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth10_100_SameRect) {
  RunPaintBenchmark("depth_10_100", 10, 100, /*same_rect=*/true);
}

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth50_1) {
  RunPaintBenchmark("depth_50_1", 50, 1);
}

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth50_1_SameRect) {
  RunPaintBenchmark("depth_50_1", 50, 1, /*same_rect=*/true);
}

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth50_100) {
  RunPaintBenchmark("depth_50_100", 50, 100);
}

TEST_F(ContainerTimingPerfTest, PaintPropagation_Depth50_100_SameRect) {
  RunPaintBenchmark("depth_50_100", 50, 100, /*same_rect=*/true);
}

TEST_F(ContainerTimingPerfTest, CacheInvalidationCycle_Depth10_1_5) {
  RunInvalidationCycleBenchmark("depth10_1_5", 10, 1, 5);
}

TEST_F(ContainerTimingPerfTest, CacheInvalidationCycle_Depth10_1_1) {
  RunInvalidationCycleBenchmark("depth10_1_1", 10, 1, 1);
}

TEST_F(ContainerTimingPerfTest, CacheInvalidationCycle_Depth10_100_5) {
  RunInvalidationCycleBenchmark("depth10_100_5", 10, 100, 5);
}

TEST_F(ContainerTimingPerfTest, CacheInvalidationCycle_Depth10_100_1) {
  RunInvalidationCycleBenchmark("depth10_100_1", 10, 100, 1);
}

TEST_F(ContainerTimingPerfTest, PaintTimeCheck_Depth1_Recording) {
  RunPaintTimeCheckBenchmark("depth_1", 1, /*stopped=*/false);
}

TEST_F(ContainerTimingPerfTest, PaintTimeCheck_Depth1_Stopped) {
  RunPaintTimeCheckBenchmark("depth_1", 1, /*stopped=*/true);
}

TEST_F(ContainerTimingPerfTest, PaintTimeCheck_Depth10_Recording) {
  RunPaintTimeCheckBenchmark("depth_10", 10, /*stopped=*/false);
}

TEST_F(ContainerTimingPerfTest, PaintTimeCheck_Depth10_Stopped) {
  RunPaintTimeCheckBenchmark("depth_10", 10, /*stopped=*/true);
}

TEST_F(ContainerTimingPerfTest, PaintTimeCheck_Depth50_Recording) {
  RunPaintTimeCheckBenchmark("depth_50", 50, /*stopped=*/false);
}

TEST_F(ContainerTimingPerfTest, PaintTimeCheck_Depth50_Stopped) {
  RunPaintTimeCheckBenchmark("depth_50", 50, /*stopped=*/true);
}

TEST_F(ContainerTimingPerfTest, ImageAttribution_100) {
  RunImageAttributionBenchmark("images_100", 100);
}

TEST_F(ContainerTimingPerfTest, ImageAttribution_1000) {
  RunImageAttributionBenchmark("images_1000", 1000);
}

}  // namespace blink
