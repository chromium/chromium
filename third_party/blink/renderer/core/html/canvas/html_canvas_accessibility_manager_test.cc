// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/canvas/html_canvas_accessibility_manager.h"

#include <array>
#include <cstddef>
#include <memory>
#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "third_party/blink/public/web/web_node.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/accessibility/ax_context.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/exported_canvas_resource.h"
#include "third_party/blink/renderer/platform/graphics/flush_reason.h"
#include "third_party/blink/renderer/platform/graphics/predefined_color_space.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/test_webgraphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/hdr_metadata.h"

namespace blink {

using HeuristicResult = HTMLCanvasAccessibilityManager::HeuristicResult;

class HTMLCanvasAccessibilityManagerTest : public PageTestBase {
 public:
  HTMLCanvasAccessibilityManagerTest()
      : PageTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUpCanvas(const String& html_content) {
    GetDocument().GetSettings()->SetScriptEnabled(true);
    GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
        html_content);
    canvas_element_ = To<HTMLCanvasElement>(GetElementById("c"));
    UpdateAllLifecyclePhasesForTest();
  }

  void WaitForAccessibilityManagerUpdate() {
    HTMLCanvasAccessibilityManager* manager =
        canvas_element_->GetAccessibilityManagerForTesting();
    ASSERT_TRUE(manager);
    manager->FlushUmaIfNeeded();
  }

  // Flushes pending accessibility updates and verifies the cache starts clean.
  AXObjectCache& FlushAXObjectCache() {
    AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
    CHECK_NE(cache, nullptr);
    cache->UpdateAXForAllDocuments();
    CHECK(!cache->IsDirty());
    return *cache;
  }

  void FlushLifecycleAndAX() {
    UpdateAllLifecyclePhasesForTest();
    FlushAXObjectCache();
    FastForwardBy(base::Milliseconds(1));
  }

 protected:
  Persistent<HTMLCanvasElement> canvas_element_;
};

TEST_F(HTMLCanvasAccessibilityManagerTest, NoAccessibilityService) {
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  EXPECT_EQ(manager, nullptr);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, IsIgnored) {
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/true);

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  EXPECT_EQ(manager, nullptr);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, TooSmall) {
  base::HistogramTester histogram_tester;
  SetUpCanvas("<body><canvas id='c' width=5 height=5></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kTooSmall, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, HasContentDrawable) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200 content=drawable></"
      "canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasContentDrawable, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, HasNonElementFallbackContent) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200>Comment</"
      "canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, HasFallbackContent) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200><button>Click</button></"
      "canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasFallbackContent, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, HasAriaRole) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200 role='img'></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, HasAriaLabel) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200 "
      "aria-label='chart'></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       EmptyOrWhitespaceAriaAttributesDoNotDisqualify) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200 role='' aria-label='   ' "
      "title=''></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport, 1);
  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
  EXPECT_TRUE(canvas_element_->GetNeedsAccessibilitySupportHeuristic());
}

TEST_F(HTMLCanvasAccessibilityManagerTest, NeedsA11ySupport) {
  base::HistogramTester histogram_tester;
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       TextRunsCountNotRecordedWhenSupportNotNeeded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200 "
      "aria-label='chart'></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes, 1);
  histogram_tester.ExpectTotalCount("Accessibility.Canvas.2DTextRunsCount", 0);
}

namespace {

class HTMLCanvasAccessibilityManagerTextRunsUmaTest
    : public HTMLCanvasAccessibilityManagerTest,
      public testing::WithParamInterface<size_t> {};

TEST_P(HTMLCanvasAccessibilityManagerTextRunsUmaTest, RecordsSample) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);
  base::HistogramTester histogram_tester;
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_TRUE(manager);
  for (size_t i = 0; i < GetParam(); ++i) {
    manager->RecordRenderedText("Text", gfx::RectF(0, i * 25.0f, 50, 20),
                                12.0f);
  }
  WaitForAccessibilityManagerUpdate();

  histogram_tester.ExpectUniqueSample("Accessibility.Canvas.2DTextRunsCount",
                                      GetParam(), 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    HTMLCanvasAccessibilityManagerTextRunsUmaTest,
    testing::Values(0,
                    1,
                    HTMLCanvasAccessibilityManager::kMaxTextRuns,
                    HTMLCanvasAccessibilityManager::kMaxTextRuns + 1));

}  // namespace

TEST_F(HTMLCanvasAccessibilityManagerTest, DynamicAriaAttributeAdded) {
  base::HistogramTester histogram_tester;
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);

  // Dynamically add an aria attribute.
  canvas_element_->setAttribute(html_names::kAriaLabelAttr,
                                AtomicString("chart"));
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(
      canvas_element_->GetAccessibilityManagerForTesting()
          ->GetHeuristicResultForTesting(),
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, IgnoredStateChanged) {
  base::HistogramTester histogram_tester;
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);

  // Simulate AXObject notifying the canvas that its ignored state changed.
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/true);
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kIsIgnored);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, DynamicFallbackContentAdded) {
  base::HistogramTester histogram_tester;
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);

  // Dynamically add fallback element content.
  auto* button = GetDocument().CreateRawElement(html_names::kButtonTag);
  canvas_element_->AppendChild(button);
  UpdateAllLifecyclePhasesForTest();
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(
      canvas_element_->GetAccessibilityManagerForTesting()
          ->GetHeuristicResultForTesting(),
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasFallbackContent);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, InitiallyIgnoredBecomesVisible) {
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/true);
  EXPECT_FALSE(canvas_element_->GetAccessibilityManagerForTesting());

  // Simulate AXObject notifying the canvas that it is no longer ignored.
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  EXPECT_TRUE(canvas_element_->GetAccessibilityManagerForTesting());
  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
}

class HTMLCanvasAccessibilityManagerCaptureTest
    : public HTMLCanvasAccessibilityManagerTest {
 public:
  void SetUp() override {
    HTMLCanvasAccessibilityManagerTest::SetUp();
    feature_list_.InitAndEnableFeature(::features::kAccessibilityCanvas);
    SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
    canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
    WaitForAccessibilityManagerUpdate();

    manager_ = canvas_element_->GetAccessibilityManagerForTesting();
    ASSERT_TRUE(manager_);
    ASSERT_TRUE(manager_->ShouldCaptureRenderedTextForTesting());
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  Persistent<HTMLCanvasAccessibilityManager> manager_;
};

TEST_F(HTMLCanvasAccessibilityManagerCaptureTest,
       RecordTextRunsVerticalSorting) {
  // "World" is lower (larger Y) so it should come second.
  manager_->RecordRenderedText("World", gfx::RectF(0, 50, 100, 20), 12.0f);
  // "Hello" is higher (smaller Y) so it should come first.
  manager_->RecordRenderedText("Hello", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  EXPECT_EQ(manager_->CanvasAnnotation(), "Hello World");
}

TEST_F(HTMLCanvasAccessibilityManagerCaptureTest,
       RecordTextRunsHorizontalSorting) {
  manager_->RecordRenderedText("World", gfx::RectF(0, 50, 100, 20), 12.0f);
  // "Again" is to the right of "World" (bounds.x() = 110) on the same line.
  manager_->RecordRenderedText("Again", gfx::RectF(110, 50, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  EXPECT_EQ(manager_->CanvasAnnotation(), "World Again");
}

TEST_F(HTMLCanvasAccessibilityManagerCaptureTest, RecordTextRunsOverwrite) {
  manager_->RecordRenderedText("Hello", gfx::RectF(0, 0, 100, 20), 12.0f);
  // Recording text in a sufficiently overlapping area should overwrite the
  // existing run.
  manager_->RecordRenderedText("Hi", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  EXPECT_EQ(manager_->CanvasAnnotation(), "Hi");
}

TEST_F(HTMLCanvasAccessibilityManagerCaptureTest, RecordTextRunsClearRegion) {
  manager_->RecordRenderedText("Hi", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->RecordRenderedText("World", gfx::RectF(0, 50, 100, 20), 12.0f);
  manager_->RecordRenderedText("Again", gfx::RectF(110, 50, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  ASSERT_EQ(manager_->CanvasAnnotation(), "Hi World Again");

  // This rect intersects mainly with the "World" run (at Y=50).
  manager_->ClearRenderedText(gfx::RectF(-10, 40, 120, 30));
  manager_->UpdateAnnotation();
  EXPECT_EQ(manager_->CanvasAnnotation(), "Hi Again");
}

TEST_F(HTMLCanvasAccessibilityManagerCaptureTest, RecordTextRunsFullClear) {
  manager_->RecordRenderedText("Hi", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->RecordRenderedText("Again", gfx::RectF(110, 50, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  ASSERT_EQ(manager_->CanvasAnnotation(), "Hi Again");

  manager_->ClearRenderedText();
  manager_->UpdateAnnotation();
  EXPECT_TRUE(manager_->CanvasAnnotation().empty());
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       EnsureAccessibilityManagerEarlyDrawing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

  // Enable accessibility complete mode.
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  ASSERT_TRUE(GetDocument().ExistingAXObjectCache());

  // Set inner HTML, but do not force layout setup.
  GetDocument().GetSettings()->SetScriptEnabled(true);
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_ = To<HTMLCanvasElement>(GetElementById("c"));

  // Verify that the layout object is indeed null.
  ASSERT_FALSE(canvas_element_->GetLayoutObject());

  // Initially accessibility_manager_ should not be initialized because it is
  // created lazily.
  EXPECT_FALSE(canvas_element_->GetAccessibilityManagerForTesting());

  // Triggering text recording should internally call
  // EnsureAccessibilityManager.
  canvas_element_->RecordRenderedText("Hello", gfx::RectF(0, 0, 100, 20),
                                      12.0f);

  // accessibility_manager_ should now be lazily initialized.
  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_TRUE(manager);

  // Because layout size is 0 (as layout object is null but physical canvas size
  // is 300x200), IsTooSmall() should result in heuristic result of kTooSmall.
  // But since the manager is initialized in text collection mode, text capture
  // should be enabled.
  EXPECT_TRUE(manager->ShouldCaptureRenderedTextForTesting());

  // Verify that the annotation was stored in the manager.
  manager->UpdateAnnotation();
  EXPECT_EQ(manager->CanvasAnnotation(), "Hello");

  // Since we haven't received AXObject ignored state yet, it shouldn't be sent
  // downstream.
  EXPECT_FALSE(manager->NeedsA11ySupport());
  EXPECT_TRUE(canvas_element_->CanvasAnnotation().empty());

  // Force layout update to assign a layout object and size before the AXObject
  // state known transition.
  UpdateAllLifecyclePhasesForTest();

  // Simulating AXObject notifying whether the canvas is ignored. Now the
  // judgment is trusted.
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);

  // The manager object should be the same, and now it should be initialized.
  CHECK_EQ(manager, canvas_element_->GetAccessibilityManagerForTesting());
  EXPECT_TRUE(manager->NeedsA11ySupport());

  // Now, the annotation is sent downstream!
  EXPECT_EQ(canvas_element_->CanvasAnnotation(), "Hello");

  // If the canvas becomes ignored, the manager updates its heuristic to
  // kIsIgnored and clears capture.
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/true);
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kIsIgnored);
  EXPECT_TRUE(canvas_element_->CanvasAnnotation().empty());
}

class HTMLCanvasAccessibilityManagerAnnotationTest
    : public HTMLCanvasAccessibilityManagerTest {
 public:
  void SetUp() override {
    HTMLCanvasAccessibilityManagerTest::SetUp();
    feature_list_.InitAndEnableFeatureWithParameters(
        ::features::kAccessibilityCanvas,
        {{"CanvasAccessibilityMode", "Advanced"}});
    ax_context_ =
        std::make_unique<AXContext>(GetDocument(), ui::kAXModeComplete);
    SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
    canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
    WaitForAccessibilityManagerUpdate();

    manager_ = canvas_element_->GetAccessibilityManagerForTesting();
    ASSERT_TRUE(manager_);
    ASSERT_TRUE(manager_->NeedsA11ySupport());
  }

  void TearDown() override {
    sii_provider_.reset();
    if (canvas_element_) {
      canvas_element_->UnregisterPlaceholderCanvas();
    }
    HTMLCanvasAccessibilityManagerTest::TearDown();
    CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
  }

  // Lazily registers `canvas_element_` as an OffscreenCanvas placeholder and
  // delivers a software-composited frame with the given `origin_clean` flag.
  void DeliverOffscreenFrame(bool origin_clean) {
    if (!sii_provider_) {
      canvas_element_->RegisterPlaceholderCanvas(
          canvas_element_->GetDomNodeId());
      sii_provider_ = TestWebGraphicsSharedImageInterfaceProvider::Create();
    }
    auto shared_image =
        sii_provider_->SharedImageInterface()
            ->CreateSharedImageForSoftwareCompositor(
                {GetN32FormatForCanvas(), gfx::Size(300, 200),
                 PredefinedColorSpaceToGfxColorSpace(
                     PredefinedColorSpace::kSRGB),
                 gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY, "test"});
    CHECK_NE(shared_image, nullptr);
    auto frame = base::MakeRefCounted<ExportedCanvasResource>(
        std::move(shared_image), gpu::SyncToken(),
        viz::TransferableResource::ResourceSource::kCanvas, gfx::HDRMetadata(),
        /*context_provider_wrapper=*/nullptr, /*accelerated_raster=*/false,
        base::NullCallback(), base::NullCallback(),
        /*use_legacy_external_canvas_resource_bitmap_path=*/false);
    frame->SetOriginClean(origin_clean);
    canvas_element_->SetOffscreenCanvasResource(std::move(frame));
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<AXContext> ax_context_;
  Persistent<HTMLCanvasAccessibilityManager> manager_;
  std::unique_ptr<TestWebGraphicsSharedImageInterfaceProvider> sii_provider_;
};

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationTriggerFromEmptyTextRuns) {
  // Initially, canvas_annotation_ is empty, which meets the "no text extracted"
  // criteria for ShouldRequestAnnotation(). So UpdateAnnotation() should start
  // the annotation timer.
  manager_->UpdateAnnotation();
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationNoTriggerWithValidTextRuns) {
  // If we record some text runs that are valid and non-empty (so
  // canvas_annotation_ is neither empty nor too long),
  // ShouldRequestAnnotation() should be false, and the timer should stop.
  manager_->RecordRenderedText("Hello", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationTriggerWithTooManyTextRuns) {
  // If too much text is extracted (exceeds kMaxTextRuns), the annotation timer
  // should be active again.
  for (size_t i = 0; i < HTMLCanvasAccessibilityManager::kMaxTextRuns + 1;
       ++i) {
    manager_->RecordRenderedText(
        "A", gfx::RectF(0, static_cast<float>(i * 50), 100, 20), 12.0f);
  }
  manager_->UpdateAnnotation();
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationTriggerOnFirstCanvasDrawing) {
  // The annotation timer is active from initialization. Stop it by recording a
  // valid text run.
  manager_->RecordRenderedText("Hello", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  ASSERT_FALSE(manager_->IsAnnotationTimerActiveForTesting());

  // Clear text runs (simulating canvas reset or redrawing).
  manager_->ClearRenderedText();

  // First draw / frame finalization: triggers the annotation timer.
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationRescheduleOnSubsequentCanvasDrawing) {
  ASSERT_LT(HTMLCanvasAccessibilityManager::kAnnotationDelay,
            HTMLCanvasAccessibilityManager::kMaxAnnotationDelay);

  // Trigger initial annotation timer scheduling.
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  ASSERT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  const base::TimeDelta kRescheduleDelay =
      HTMLCanvasAccessibilityManager::kAnnotationDelay / 2;

  // Fast forward by reschedule interval.
  FastForwardBy(kRescheduleDelay);
  ASSERT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  // Second draw reschedules the timer.
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  // Fast forward a little before another complete annotation delay.
  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay -
                HTMLCanvasAccessibilityManager::kAnnotationDelay / 10);
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationFiresAfterCanvasDrawingDelay) {
  // Trigger initial annotation timer scheduling.
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  ASSERT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  // Fast forward past the annotation delay.
  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay +
                HTMLCanvasAccessibilityManager::kAnnotationDelay / 10);

  // The timer must have fired and become inactive.
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationTriggerFromContinuousCanvasDrawing) {
  // First draw / frame finalization.
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  const base::TimeDelta kDrawInterval =
      HTMLCanvasAccessibilityManager::kAnnotationDelay / 10;
  base::TimeDelta total_draw_time = base::TimeDelta();

  // Continuously draw at small intervals and check that annotation stays
  // scheduled until the total drawn time is above the threshold.
  while (total_draw_time <
         HTMLCanvasAccessibilityManager::kMaxAnnotationDelay) {
    FastForwardBy(kDrawInterval);
    canvas_element_->PostFinalizeFrame(FlushReason::kOther);
    EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());
    total_draw_time += kDrawInterval;
  }

  // At this point, total_draw_time is >= kMaxAnnotationDelay.
  // The last slot where we rescheduled was at (total_draw_time -
  // kDrawInterval). So the timer is scheduled to run at: (total_draw_time -
  // kDrawInterval) + HTMLCanvasAccessibilityManager::kAnnotationDelay
  //
  // Since we are currently at total_draw_time, the remaining time until the
  // timer fires is exactly: HTMLCanvasAccessibilityManager::kAnnotationDelay -
  // kDrawInterval
  //
  // For safety, fast forward by a duration slightly less than this remaining
  // time and check that the timer is still active.
  const base::TimeDelta time_before_fire =
      HTMLCanvasAccessibilityManager::kAnnotationDelay - kDrawInterval -
      kDrawInterval;
  FastForwardBy(time_before_fire);
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  // Fast forward past the fire time and check that it has fired (inactive).
  FastForwardBy(kDrawInterval * 2);
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       AnnotationNeededSignalPropagation) {
  // Verify that canvas_element_->HasRequestedAnnotation() is initially false.
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());

  // Call PostFinalizeFrame to trigger `annotation_timer_` scheduling (since
  // `text_runs_` is empty).
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());

  // Fast forward by the annotation delay to let the timer fire.
  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay);
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());

  // Verify that canvas_element_->HasRequestedAnnotation() becomes true.
  EXPECT_TRUE(canvas_element_->HasRequestedAnnotation());

  // Access the WebAXObject for the canvas element.
  WebAXObject web_ax_object = WebAXObject::FromWebNode(canvas_element_.Get());
  ASSERT_FALSE(web_ax_object.IsNull());

  // Verify web_ax_object.HasRequestedAnnotation() is true.
  EXPECT_TRUE(web_ax_object.HasRequestedAnnotation());

  // Reset it back to false by calling
  // web_ax_object.ClearHasRequestedAnnotation().
  web_ax_object.ClearHasRequestedAnnotation();
  EXPECT_FALSE(web_ax_object.HasRequestedAnnotation());
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       TaintedCanvasDoesNotScheduleOrRequestAnnotation) {
  AXObjectCache& cache = FlushAXObjectCache();
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  // Transitioning from clean to origin-tainted cancels the pending annotation
  // timer and marks the canvas element dirty once so AXCanvasAnnotator can drop
  // any cached annotation state.
  canvas_element_->SetOriginTainted();
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());
  EXPECT_TRUE(cache.IsDirty());

  // Subsequent frames on an already-tainted canvas must neither schedule
  // annotation
  // nor redundantly re-dirty the accessibility tree on every frame.
  FlushAXObjectCache();
  canvas_element_->SetOriginTainted();
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
  EXPECT_FALSE(cache.IsDirty());

  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay);
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());

  WebAXObject web_ax_object = WebAXObject::FromWebNode(canvas_element_.Get());
  ASSERT_FALSE(web_ax_object.IsNull());
  EXPECT_FALSE(web_ax_object.HasRequestedAnnotation());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       TaintedCanvasCapturesRenderedTextWithoutSchedulingAnnotation) {
  canvas_element_->SetOriginTainted();
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  ASSERT_FALSE(manager_->IsAnnotationTimerActiveForTesting());

  // Same-origin Basic Mode text drawn via fillText/strokeText remains
  // functional on a tainted canvas without scheduling annotation.
  manager_->RecordRenderedText("Label", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  EXPECT_EQ(manager_->CanvasAnnotation(), "Label");
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       TaintedAfterAnnotationRequestedClearsRequestAndMarksDirty) {
  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay);
  WebAXObject web_ax_object = WebAXObject::FromWebNode(canvas_element_.Get());
  ASSERT_FALSE(web_ax_object.IsNull());
  AXObjectCache& cache = FlushAXObjectCache();
  ASSERT_TRUE(web_ax_object.HasRequestedAnnotation());

  // Tainting before serialization consumes the request clears
  // `HasRequestedAnnotation()` and marks the element dirty so stale
  // annotation state can be flushed.
  canvas_element_->SetOriginTainted();
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());
  EXPECT_FALSE(web_ax_object.HasRequestedAnnotation());
  EXPECT_TRUE(cache.IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       HeuristicExitClearsAnnotationRequestAndSubsequentTaintMarksDirty) {
  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay);
  ASSERT_TRUE(canvas_element_->HasRequestedAnnotation());

  // Adding an aria-label transitions out of kNeedsA11ySupport and clears the
  // pending annotation request.
  canvas_element_->setAttribute(html_names::kAriaLabelAttr,
                                AtomicString("Chart"));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(manager_->NeedsA11ySupport());
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());

  // Tainting after exiting kNeedsA11ySupport still marks the element dirty so
  // cached pre-taint annotation text is purged.
  AXObjectCache& cache = FlushAXObjectCache();
  canvas_element_->SetOriginTainted();
  EXPECT_TRUE(cache.IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       TaintedOffscreenCanvasFrameCancelsAnnotationAndMarksDirtyOnce) {
  // Deliver an origin-clean OffscreenCanvas frame and let the annotation timer
  // fire.
  DeliverOffscreenFrame(/*origin_clean=*/true);
  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay);
  ASSERT_TRUE(canvas_element_->HasRequestedAnnotation());
  AXObjectCache& cache = FlushAXObjectCache();

  // Delivering a tainted OffscreenCanvas frame clears the pending annotation
  // request and marks the placeholder dirty once even though
  // SetOriginTainted() is not invoked on HTMLCanvasElement.
  DeliverOffscreenFrame(/*origin_clean=*/false);
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
  EXPECT_FALSE(canvas_element_->HasRequestedAnnotation());
  EXPECT_TRUE(cache.IsDirty());

  // Subsequent tainted OffscreenCanvas frames do not redundantly re-dirty the
  // accessibility cache.
  FlushAXObjectCache();
  DeliverOffscreenFrame(/*origin_clean=*/false);
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
  EXPECT_FALSE(cache.IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       TaintedBeforeUnignoredPostTaskDrainsMarksDirty) {
  // Hide the canvas via CSS visibility and drain the posted
  // NotifyCanvasIgnoredStateChanged(true) task.
  canvas_element_->setAttribute(html_names::kStyleAttr,
                                AtomicString("visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();
  FlushAXObjectCache();
  FastForwardBy(base::TimeDelta());
  ASSERT_EQ(manager_->GetIsIgnored(), true);

  // Restore visibility and serialize the AX tree. AXObject becomes unignored
  // synchronously while NotifyCanvasIgnoredStateChanged(false) remains queued,
  // leaving `manager_->GetIsIgnored()` temporarily true.
  canvas_element_->setAttribute(html_names::kStyleAttr,
                                AtomicString("visibility: visible"));
  UpdateAllLifecyclePhasesForTest();
  AXObjectCache& cache = FlushAXObjectCache();
  ASSERT_EQ(manager_->GetIsIgnored(), true);

  // Tainting before the queued unignored notification runs still marks the
  // element dirty immediately.
  canvas_element_->SetOriginTainted();
  EXPECT_TRUE(cache.IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       TaintingWhenCanvasReadingDisabledDoesNotMarkDirty) {
  GetDocument().GetSettings()->SetDisableReadingFromCanvas(true);
  AXObjectCache& cache = FlushAXObjectCache();

  // OriginClean() is already false when canvas readback is disabled by
  // settings, so SetOriginTainted() is not a clean-to-tainted transition.
  canvas_element_->SetOriginTainted();
  EXPECT_FALSE(cache.IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerAnnotationTest,
       ClearingTaintedCanvasReenablesAnnotation) {
  // Attach a 2D context so resetting width clears the canvas and resets its
  // origin-clean flag per the HTML specification.
  CanvasContextCreationAttributesCore attributes;
  ASSERT_NE(canvas_element_->GetCanvasRenderingContext(
                GetDocument().GetExecutionContext(), "2d", attributes),
            nullptr);

  canvas_element_->SetOriginTainted();
  ASSERT_FALSE(manager_->IsAnnotationTimerActiveForTesting());

  // Resetting width clears the 2D canvas and transitions it back to
  // origin-clean, allowing subsequent draws to schedule and request annotation
  // again.
  canvas_element_->setWidth(canvas_element_->width(),
                            IGNORE_EXCEPTION_FOR_TESTING);
  AXObjectCache& cache = FlushAXObjectCache();
  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  EXPECT_TRUE(manager_->IsAnnotationTimerActiveForTesting());

  FastForwardBy(HTMLCanvasAccessibilityManager::kAnnotationDelay);
  EXPECT_TRUE(canvas_element_->HasRequestedAnnotation());
  EXPECT_TRUE(cache.IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       AnnotationTriggeredOnAccessibilityEnabledLater) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ::features::kAccessibilityCanvas,
      {{"CanvasAccessibilityMode", "Advanced"}});

  // Set up canvas without accessibility active initially.
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");

  // No active AXContext, no manager yet.
  EXPECT_FALSE(canvas_element_->GetAccessibilityManagerForTesting());

  // Now, enable accessibility.
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_TRUE(manager);
  EXPECT_TRUE(manager->NeedsA11ySupport());

  // Since accessibility was enabled later, the manager should schedule
  // annotation
  // immediately.
  EXPECT_TRUE(manager->IsAnnotationTimerActiveForTesting());
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       PreCreatedManagerForUkmStillInitializesWhenAXEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ::features::kAccessibilityCanvas,
      {{"CanvasAccessibilityMode", "Advanced"}});
  base::HistogramTester histogram_tester;

  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");

  // Early text drawing creates `accessibility_manager_` with
  // `is_ignored = std::nullopt`.
  canvas_element_->RecordRenderedText("Hello", gfx::RectF(0, 0, 100, 20),
                                      12.0f);
  // UKM heuristic evaluation before AXObject creation computes
  // `kNeedsA11ySupport` statelessly without mutating the manager.
  EXPECT_TRUE(canvas_element_->GetNeedsAccessibilitySupportHeuristic());

  // When AXObject subsequently reports `is_ignored = false`, `SetIsIgnored`
  // must initialize full AX annotation (starting `uma_timer_` and scheduling
  // the annotation request).
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_TRUE(manager);
  EXPECT_TRUE(manager->NeedsA11ySupport());
  EXPECT_TRUE(manager->ShouldCaptureRenderedTextForTesting());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport, 1);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       DynamicAriaAttributeRemovedRestoresNeedsA11ySupport) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200 "
      "aria-label='chart'></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(
      canvas_element_->GetAccessibilityManagerForTesting()
          ->GetHeuristicResultForTesting(),
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes);

  // Removing the aria attribute dynamically updates heuristic.
  canvas_element_->removeAttribute(html_names::kAriaLabelAttr);
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       DynamicFallbackContentRemovedRestoresNeedsA11ySupport) {
  base::HistogramTester histogram_tester;
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200><button "
      "id='btn'>Click</button></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(
      canvas_element_->GetAccessibilityManagerForTesting()
          ->GetHeuristicResultForTesting(),
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasFallbackContent);

  // Removing the fallback element content dynamically updates heuristic.
  auto* button = GetElementById("btn");
  ASSERT_TRUE(button);
  canvas_element_->RemoveChild(button);
  UpdateAllLifecyclePhasesForTest();
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting()
                ->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       ComputeHeuristicResultStaticDirectEvaluation) {
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");

  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas_element_,
                /*is_ignored=*/true),
            HTMLCanvasAccessibilityManager::HeuristicResult::kIsIgnored);
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas_element_,
                /*is_ignored=*/false),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       AriaHiddenTrueVsFalseIgnoredEstimation) {
  SetUpCanvas(
      "<body><canvas id='c' width=300 height=200 "
      "aria-hidden='false'></canvas></body>");
  // aria-hidden='false' should not be estimated as ignored for UKM.
  EXPECT_TRUE(canvas_element_->GetNeedsAccessibilitySupportHeuristic());

  canvas_element_->setAttribute(html_names::kAriaHiddenAttr,
                                AtomicString("true"));
  // aria-hidden='true' should be estimated as ignored for UKM.
  EXPECT_FALSE(canvas_element_->GetNeedsAccessibilitySupportHeuristic());
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       IgnoredCanvasDoesNotCaptureTextOnDraw) {
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/true);

  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting(), nullptr);
  EXPECT_FALSE(canvas_element_->ShouldCaptureRenderedText());

  // Drawing text should not allocate a manager with speculative capture.
  canvas_element_->RecordRenderedText("Ignored text", gfx::RectF(0, 0, 50, 20),
                                      12);
  EXPECT_EQ(canvas_element_->GetAccessibilityManagerForTesting(), nullptr);
  EXPECT_FALSE(canvas_element_->ShouldCaptureRenderedText());
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       CanvasAnnotationClearedOnHeuristicExit) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_NE(manager, nullptr);
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);

  manager->RecordRenderedText("Test Annotation", gfx::RectF(0, 0, 100, 20), 12);
  // In production, UpdateAnnotation() is called automatically during canvas
  // frame finalization (in HTMLCanvasElement::PostFinalizeFrame()). Because
  // this test records text runs directly without executing a full rendering
  // pass, UpdateAnnotation() must be called explicitly to synthesize
  // canvas_annotation_.
  manager->UpdateAnnotation();
  EXPECT_EQ(manager->CanvasAnnotation(), "Test Annotation");

  // Adding an aria attribute transitions out of kNeedsA11ySupport and clears
  // any annotation.
  canvas_element_->setAttribute(html_names::kAriaLabelAttr,
                                AtomicString("chart"));
  WaitForAccessibilityManagerUpdate();

  EXPECT_EQ(
      manager->GetHeuristicResultForTesting(),
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes);
  EXPECT_TRUE(manager->CanvasAnnotation().empty());
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       IsTooSmallFallbackToIntrinsicSizeBeforeLayout) {
  auto* canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  canvas->SetSize(gfx::Size(300, 200));
  // Canvas is not attached to layout tree, so GetLayoutObject() is nullptr.
  EXPECT_EQ(canvas->GetLayoutObject(), nullptr);
  // ComputeHeuristicResult should use intrinsic size and not treat as too
  // small.
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas, /*is_ignored=*/false),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       OffscreenCanvasStandaloneDoesNotCaptureText) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

  auto* offscreen = OffscreenCanvas::Create(
      ToScriptStateForMainWorld(GetDocument().GetFrame()), 300, 200);
  EXPECT_FALSE(offscreen->HasPlaceholderCanvas());
  EXPECT_FALSE(offscreen->ShouldCaptureRenderedText());
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       OffscreenCanvasWithPlaceholderCapturesText) {
  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  DOMNodeId canvas_id = canvas_element_->GetDomNodeId();

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);
    auto* offscreen = OffscreenCanvas::Create(
        ToScriptStateForMainWorld(GetDocument().GetFrame()), 300, 200,
        /*client_id=*/0, /*sink_id=*/0, canvas_id);
    EXPECT_TRUE(offscreen->HasPlaceholderCanvas());
    EXPECT_TRUE(offscreen->ShouldCaptureRenderedText());
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(::features::kAccessibilityCanvas);
    auto* offscreen = OffscreenCanvas::Create(
        ToScriptStateForMainWorld(GetDocument().GetFrame()), 300, 200,
        /*client_id=*/0, /*sink_id=*/0, canvas_id);
    EXPECT_TRUE(offscreen->HasPlaceholderCanvas());
    EXPECT_FALSE(offscreen->ShouldCaptureRenderedText());
  }
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       DisabledFeatureDoesNotCaptureTextOrMarkDirtyOnFrame) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(::features::kAccessibilityCanvas);
  base::HistogramTester histogram_tester;

  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
  ASSERT_NE(cache, nullptr);

  SetUpCanvas("<body><canvas id='c' width=300 height=200></canvas></body>");
  canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
  WaitForAccessibilityManagerUpdate();

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_NE(manager, nullptr);
  // Heuristic evaluation and UMA still run when the feature flag is disabled.
  EXPECT_TRUE(manager->NeedsA11ySupport());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.Canvas.HeuristicResult",
      HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport, 1);
  histogram_tester.ExpectTotalCount("Accessibility.Canvas.2DTextRunsCount", 0);

  // Text capture and frame-end annotation updates must be suppressed when the
  // feature flag is disabled.
  EXPECT_FALSE(manager->ShouldCaptureRenderedTextForTesting());

  cache->UpdateAXForAllDocuments();
  ASSERT_FALSE(cache->IsDirty());

  canvas_element_->PostFinalizeFrame(FlushReason::kOther);
  EXPECT_FALSE(cache->IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerCaptureTest,
       TaintedCanvasDoesNotMarkDirtyInBasicMode) {
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  AXObjectCache& cache = FlushAXObjectCache();

  canvas_element_->SetOriginTainted();
  EXPECT_FALSE(manager_->IsAnnotationTimerActiveForTesting());
  EXPECT_FALSE(cache.IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerCaptureTest,
       UpdateAnnotationMarksDirtyOnlyWhenChanged) {
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
  ASSERT_NE(cache, nullptr);

  cache->UpdateAXForAllDocuments();
  ASSERT_FALSE(cache->IsDirty());

  // Updating with empty text runs when the annotation is already empty should
  // not mark the accessibility cache dirty.
  manager_->UpdateAnnotation();
  EXPECT_FALSE(cache->IsDirty());

  // Updating with a new text run changes the annotation and marks the element
  // dirty.
  manager_->RecordRenderedText("Hello", gfx::RectF(0, 0, 100, 20), 12.0f);
  manager_->UpdateAnnotation();
  EXPECT_EQ(manager_->CanvasAnnotation(), "Hello");
  EXPECT_TRUE(cache->IsDirty());

  // Subsequent updates with identical text runs should not mark the element
  // dirty again.
  cache->UpdateAXForAllDocuments();
  ASSERT_FALSE(cache->IsDirty());
  manager_->UpdateAnnotation();
  EXPECT_FALSE(cache->IsDirty());

  // Clearing text runs transitions the annotation back to empty and marks the
  // element dirty.
  manager_->ClearRenderedText();
  manager_->UpdateAnnotation();
  EXPECT_TRUE(manager_->CanvasAnnotation().empty());
  EXPECT_TRUE(cache->IsDirty());
}

TEST_F(HTMLCanvasAccessibilityManagerTest, HasAriaDetailsAndRoleDescription) {
  constexpr auto kHtmlCases = std::to_array<std::string_view>({
      "<body><canvas id='c' width=300 height=200 "
      "aria-details='d'></canvas><div id='d'>Details</div></body>",
      "<body><canvas id='c' width=300 height=200 "
      "aria-roledescription='diagram'></canvas></body>",
  });
  for (std::string_view html : kHtmlCases) {
    SCOPED_TRACE(html);
    base::HistogramTester histogram_tester;
    SetUpCanvas(String::FromUtf8(html));
    canvas_element_->OnAxObjectIgnoredStateChanged(/*is_ignored=*/false);
    WaitForAccessibilityManagerUpdate();

    histogram_tester.ExpectUniqueSample(
        "Accessibility.Canvas.HeuristicResult",
        HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes, 1);
  }
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       ReverseAriaRelationsSuppressSupport) {
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  constexpr auto kAttrs = std::to_array<std::string_view>(
      {"aria-owns", "aria-controls", "aria-details", "aria-labeledby",
       "aria-labelledby", "aria-describedby"});
  for (std::string_view attr : kAttrs) {
    SCOPED_TRACE(attr);
    String html =
        StrCat({"<body><div id='src' ", String::FromUtf8(attr),
                "='c'>Source</div>"
                "<canvas id='c' width=300 height=200></canvas></body>"});
    SetUpCanvas(html);
    FlushAXObjectCache();

    EXPECT_EQ(
        HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
            *canvas_element_, /*is_ignored=*/false),
        HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes);
  }
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       ReverseAriaElementReflectionSuppressesSupport) {
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  SetUpCanvas(
      "<body><div id='src'>Source</div>"
      "<canvas width=300 height=200></canvas></body>");
  auto* canvas = To<HTMLCanvasElement>(QuerySelector("canvas"));
  ASSERT_TRUE(canvas);
  FlushAXObjectCache();
  ASSERT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas, /*is_ignored=*/false),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(
      "document.getElementById('src').ariaControlsElements = "
      "[document.querySelector('canvas')];")
      ->RunScript(GetDocument().domWindow());
  FlushAXObjectCache();

  EXPECT_EQ(
      HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
          *canvas, /*is_ignored=*/false),
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       ReverseAriaRelationsNegativeAndStaleAndShadowDom) {
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);

  // Unrelated ID does not match.
  SetUpCanvas(
      "<body><div id='src' aria-controls='other'>Source</div>"
      "<div id='other'>Other</div>"
      "<canvas id='c' width=300 height=200></canvas></body>");
  FlushAXObjectCache();
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas_element_, /*is_ignored=*/false),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);

  // Adding and then removing aria-controls clears the relation even if
  // AXRelationCache retains stale entries.
  Element* src = GetElementById("src");
  ASSERT_TRUE(src);
  src->setAttribute(html_names::kAriaControlsAttr, AtomicString("c"));
  FlushAXObjectCache();
  EXPECT_EQ(
      HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
          *canvas_element_, /*is_ignored=*/false),
      HTMLCanvasAccessibilityManager::HeuristicResult::kHasAriaAttributes);

  src->removeAttribute(html_names::kAriaControlsAttr);
  FlushAXObjectCache();
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas_element_, /*is_ignored=*/false),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);

  // Cross-ShadowDOM TreeScope isolation: aria-controls inside a shadow root
  // does not match a light-DOM canvas with the same id.
  SetUpCanvas(
      "<body><div id='host'></div>"
      "<canvas id='c' width=300 height=200></canvas></body>");
  ShadowRoot& shadow =
      GetElementById("host")->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow.SetInnerHTMLWithoutTrustedTypes("<div aria-controls='c'></div>");
  UpdateAllLifecyclePhasesForTest();
  FlushAXObjectCache();
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas_element_, /*is_ignored=*/false),
            HTMLCanvasAccessibilityManager::HeuristicResult::kNeedsA11ySupport);
}

TEST_F(HTMLCanvasAccessibilityManagerTest, ManagedByApplicationPositive) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);

  // Case 1: role="application" ancestor + offscreen aria-live + offscreen
  // role="textbox" proxy.
  SetUpCanvas(R"(
      <body role='application'>
        <div aria-live='polite'
             style='position:absolute; left:-9999px; width:1px; height:1px;'>
        </div>
        <div role='textbox' contenteditable='true'
             style='position:absolute; left:-9999px; width:1px; height:1px;'>
        </div>
        <canvas id='c' width=300 height=200></canvas>
      </body>)");
  FlushAXObjectCache();
  FastForwardBy(base::Milliseconds(1));

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kManagedByApplication);
  EXPECT_FALSE(manager->NeedsA11ySupport());

  // Case 2: non-focusable pointer-events:none canvas + offscreen aria-live +
  // focused role="textbox" proxy (without role="application" ancestor).
  SetUpCanvas(R"(
      <body>
        <div aria-live='assertive' style='opacity:0; width:1px; height:1px;'>
        </div>
        <div id='tb' role='textbox' tabindex='0'></div>
        <canvas id='c' width=300 height=200
                style='pointer-events:none;'></canvas>
      </body>)");
  GetElementById("tb")->Focus();
  FlushLifecycleAndAX();

  manager = canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kManagedByApplication);
  EXPECT_FALSE(manager->NeedsA11ySupport());
}

namespace {

struct ManagedByApplicationNegativeTestCase {
  const char* name;
  const char* html;
};

class HTMLCanvasAccessibilityManagerManagedByApplicationNegativeTest
    : public HTMLCanvasAccessibilityManagerTest,
      public testing::WithParamInterface<ManagedByApplicationNegativeTestCase> {
};

TEST_P(HTMLCanvasAccessibilityManagerManagedByApplicationNegativeTest,
       NeedsA11ySupport) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);

  SetUpCanvas(GetParam().html);
  FlushAXObjectCache();
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas_element_, /*is_ignored=*/false),
            HeuristicResult::kNeedsA11ySupport);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    HTMLCanvasAccessibilityManagerManagedByApplicationNegativeTest,
    testing::Values(
        ManagedByApplicationNegativeTestCase{
            "ApplicationAlone",
            R"(<body role='application'>
                 <canvas id='c' width=300 height=200></canvas>
               </body>)",
        },
        ManagedByApplicationNegativeTestCase{
            "LiveRegionWithoutTextbox",
            R"(<body role='application'>
                 <div aria-live='polite'
                      style='position:absolute; left:-9999px; width:1px; height:1px;'>
                 </div>
                 <canvas id='c' width=300 height=200></canvas>
               </body>)",
        },
        ManagedByApplicationNegativeTestCase{
            "TextboxWithoutLiveRegion",
            R"(<body role='application'>
                 <div role='textbox' contenteditable='true'
                      style='position:absolute; left:-9999px; width:1px; height:1px;'>
                 </div>
                 <canvas id='c' width=300 height=200></canvas>
               </body>)",
        },
        ManagedByApplicationNegativeTestCase{
            "NonAncestorApplication",
            R"(<body>
                 <div role='application'></div>
                 <div aria-live='polite'
                      style='position:absolute; left:-9999px; width:1px; height:1px;'>
                 </div>
                 <div role='textbox' contenteditable='true'
                      style='position:absolute; left:-9999px; width:1px; height:1px;'>
                 </div>
                 <canvas id='c' width=300 height=200></canvas>
               </body>)",
        },
        ManagedByApplicationNegativeTestCase{
            "VisibleLiveRegion",
            R"(<body role='application'>
                 <div aria-live='polite' style='width:200px; height:50px;'>
                   Status
                 </div>
                 <div role='textbox' contenteditable='true'
                      style='position:absolute; left:-9999px; width:1px; height:1px;'>
                 </div>
                 <canvas id='c' width=300 height=200></canvas>
               </body>)",
        },
        ManagedByApplicationNegativeTestCase{
            "UnclippedEmptyLiveRegion",
            R"(<body role='application' style='margin:0;'>
                 <div aria-live='polite'></div>
                 <div role='textbox' contenteditable='true'
                      style='position:absolute; left:-9999px; width:1px; height:1px;'>
                 </div>
                 <canvas id='c' width=300 height=200></canvas>
               </body>)",
        },
        ManagedByApplicationNegativeTestCase{
            "BelowTheFoldVisibleElements",
            R"(<body role='application'>
                 <canvas id='c' width=300 height=200></canvas>
                 <div aria-live='polite'
                      style='margin-top:2000px; width:200px; height:50px;'>
                   Status
                 </div>
                 <div role='textbox' contenteditable='true'
                      style='width:200px; height:20px;'></div>
               </body>)",
        }),
    [](const testing::TestParamInfo<ManagedByApplicationNegativeTestCase>&
           info) { return info.param.name; });

}  // namespace

TEST_F(HTMLCanvasAccessibilityManagerTest,
       ManagedByApplicationDynamicMechanismUpdate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);

  SetUpCanvas(R"(
      <body role='application'>
        <canvas id='c' width=300 height=200></canvas>
      </body>)");
  FlushAXObjectCache();
  FastForwardBy(base::Milliseconds(1));

  HTMLCanvasAccessibilityManager* manager =
      canvas_element_->GetAccessibilityManagerForTesting();
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kNeedsA11ySupport);
  EXPECT_TRUE(manager->NeedsA11ySupport());

  // Dynamically add an offscreen live region and offscreen textbox proxy.
  Element* live = GetDocument().CreateRawElement(html_names::kDivTag);
  live->setAttribute(html_names::kAriaLiveAttr, AtomicString("polite"));
  live->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:-9999px; width:1px; height:1px;"));
  GetDocument().body()->AppendChild(live);

  Element* textbox = GetDocument().CreateRawElement(html_names::kDivTag);
  textbox->setAttribute(html_names::kRoleAttr, AtomicString("textbox"));
  textbox->setAttribute(html_names::kContenteditableAttr, AtomicString("true"));
  textbox->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:-9999px; width:1px; height:1px;"));
  GetDocument().body()->AppendChild(textbox);
  FlushLifecycleAndAX();

  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kManagedByApplication);
  EXPECT_FALSE(manager->NeedsA11ySupport());

  // Setting aria-hidden="true" on the live region transitions back to
  // kNeedsA11ySupport; removing aria-hidden restores kManagedByApplication.
  live->setAttribute(html_names::kAriaHiddenAttr, AtomicString("true"));
  FlushLifecycleAndAX();
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kNeedsA11ySupport);
  EXPECT_TRUE(manager->NeedsA11ySupport());

  live->removeAttribute(html_names::kAriaHiddenAttr);
  FlushLifecycleAndAX();
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kManagedByApplication);

  // Removing aria-live clears tracking and transitions back to
  // kNeedsA11ySupport; restoring it and detaching textbox also clears tracking.
  live->removeAttribute(html_names::kAriaLiveAttr);
  FlushLifecycleAndAX();
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kNeedsA11ySupport);

  live->setAttribute(html_names::kAriaLiveAttr, AtomicString("polite"));
  FlushLifecycleAndAX();
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kManagedByApplication);

  textbox->remove();
  FlushLifecycleAndAX();
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kNeedsA11ySupport);

  // Dynamically adding role="application" to an ancestor re-evaluates the
  // canvas heuristic when the custom-app mechanism is present.
  GetDocument().body()->removeAttribute(html_names::kRoleAttr);
  GetDocument().body()->AppendChild(textbox);
  FlushLifecycleAndAX();
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kNeedsA11ySupport);

  GetDocument().body()->setAttribute(html_names::kRoleAttr,
                                     AtomicString("application"));
  FlushLifecycleAndAX();
  EXPECT_EQ(manager->GetHeuristicResultForTesting(),
            HeuristicResult::kManagedByApplication);
}

class HTMLCanvasAccessibilityManagerSimTest : public SimTest {
 public:
  HTMLCanvasAccessibilityManagerSimTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  HTMLCanvasElement* SetUpIframeWithTextboxProxy(const StringView& iframe_url) {
    feature_list_.InitAndEnableFeature(::features::kAccessibilityCanvas);
    SimRequest main_resource("https://example.com/index.html", "text/html");
    SimRequest iframe_resource(iframe_url.ToString(), "text/html");
    LoadURL("https://example.com/index.html");
    String html = StrCat(
        {"<body role='application'>"
         "<div aria-live='polite' "
         "style='position:absolute; left:-9999px; width:1px; height:1px;'>"
         "</div>"
         "<iframe src='",
         iframe_url,
         "' style='width:1px; height:1px; border:0;'></iframe>"
         "<canvas id='c' width=300 height=200></canvas>"
         "</body>"});
    main_resource.Complete(html);
    iframe_resource.Complete(
        "<body><div role='textbox' contenteditable='true'></div></body>");

    main_ax_context_ =
        std::make_unique<AXContext>(GetDocument(), ui::kAXModeComplete);
    auto* iframe = To<HTMLIFrameElement>(
        GetDocument().QuerySelector(AtomicString("iframe")));
    if (!iframe) {
      return nullptr;
    }
    auto* child_frame = DynamicTo<LocalFrame>(iframe->ContentFrame());
    Document* child_doc = child_frame ? child_frame->GetDocument() : nullptr;
    if (!child_doc) {
      return nullptr;
    }
    child_ax_context_ =
        std::make_unique<AXContext>(*child_doc, ui::kAXModeComplete);

    Compositor().BeginFrame();
    AXObjectCache* main_cache = GetDocument().ExistingAXObjectCache();
    AXObjectCache* child_cache = child_doc->ExistingAXObjectCache();
    if (!main_cache || !child_cache) {
      return nullptr;
    }
    main_cache->UpdateAXForAllDocuments();
    child_cache->UpdateAXForAllDocuments();

    return To<HTMLCanvasElement>(
        GetDocument().getElementById(AtomicString("c")));
  }

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<AXContext> main_ax_context_;
  std::unique_ptr<AXContext> child_ax_context_;
};

TEST_F(HTMLCanvasAccessibilityManagerSimTest,
       ManagedByApplicationIframeTextboxProxy) {
  HTMLCanvasElement* canvas =
      SetUpIframeWithTextboxProxy("https://example.com/frame.html");
  ASSERT_TRUE(canvas);
  AXObjectCache* main_cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(main_cache);
  EXPECT_TRUE(main_cache->HasCustomAppA11yMechanism());
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas, /*is_ignored=*/false),
            HeuristicResult::kManagedByApplication);
}

TEST_F(HTMLCanvasAccessibilityManagerSimTest,
       CrossOriginIframeTextboxProxyIgnored) {
  HTMLCanvasElement* canvas =
      SetUpIframeWithTextboxProxy("https://other.com/frame.html");
  ASSERT_TRUE(canvas);
  AXObjectCache* main_cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(main_cache);
  EXPECT_FALSE(main_cache->HasCustomAppA11yMechanism());
  EXPECT_EQ(HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
                *canvas, /*is_ignored=*/false),
            HeuristicResult::kNeedsA11ySupport);
}

TEST_F(HTMLCanvasAccessibilityManagerTest,
       DisabledFeatureSkipsCustomAppA11yTracking) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kAccessibilityCanvas,
           ::features::kEnableCollectAccessibilityHeuristicInCanvasUkm});
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);

  SetUpCanvas(R"(
      <body role='application'>
        <div aria-live='polite'
             style='position:absolute; left:-9999px; width:1px; height:1px;'>
        </div>
        <div role='textbox' contenteditable='true'
             style='position:absolute; left:-9999px; width:1px; height:1px;'>
        </div>
        <canvas id='c' width=300 height=200></canvas>
      </body>)");
  FlushAXObjectCache();
  AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(cache);
  EXPECT_FALSE(cache->HasCustomAppA11yMechanism());
}

}  // namespace blink
