// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/memory_coordinator/memory_consumer_registry.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/test/scoped_feature_list.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/svg/svg_text_element.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/font_global_context.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

// This test suite verifies that after font changes (e.g., font loaded), we do
// not invalidate the full document's style or layout, but for affected elements
// only.
class FontUpdateInvalidationTest : public SimTest {
 public:
  explicit FontUpdateInvalidationTest(
      std::optional<base::test::TaskEnvironment::TimeSource> time_source =
          std::nullopt)
      : SimTest(time_source) {}

 protected:
  static Vector<char> ReadAhemWoff2() {
    return *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2"));
  }
};

TEST_F(FontUpdateInvalidationTest, PartialLayoutInvalidationAfterFontLoading) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
      #reference {
        font: 25px/1 monospace;
      }
    </style>
    <div><span id=target>0123456789</span></div>
    <div><span id=reference>0123456789</div>
  )HTML");

  // First rendering the page with fallback
  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  Element* reference = GetElementById("reference");

  EXPECT_GT(250, target->OffsetWidth());
  EXPECT_GT(250, reference->OffsetWidth());

  // Finish font loading, and trigger invalidations.
  font_resource.Complete(ReadAhemWoff2());
  GetDocument().GetStyleEngine().InvalidateStyleAndLayoutForFontUpdates();

  // No element is marked for style recalc, since no computed style is changed.
  EXPECT_EQ(kNoStyleChange, target->GetStyleChangeType());
  EXPECT_EQ(kNoStyleChange, reference->GetStyleChangeType());

  // Only elements that had pending custom fonts are marked for relayout.
  EXPECT_TRUE(target->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(reference->GetLayoutObject()->NeedsLayout());

  Compositor().BeginFrame();
  EXPECT_EQ(250, target->OffsetWidth());
  EXPECT_GT(250, reference->OffsetWidth());

  main_resource.Finish();
}

TEST_F(FontUpdateInvalidationTest,
       PartialLayoutInvalidationAfterFontLoadingSVG) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
      #reference {
        font: 25px/1 monospace;
      }
    </style>
    <svg><text id=target dx=0,10 transform="scale(3)">0123456789</text></svg>
    <svg><text id=reference dx=0,10>0123456789</text></svg>
  )HTML");

  // First rendering the page with fallback
  Compositor().BeginFrame();

  auto* target = To<SVGTextElement>(GetElementById("target"));
  auto* reference = To<SVGTextElement>(GetElementById("reference"));

  EXPECT_GT(250 + 10, target->GetBBox().width());
  EXPECT_GT(250 + 10, reference->GetBBox().width());

  // Finish font loading, and trigger invalidations.
  font_resource.Complete(ReadAhemWoff2());
  // FontFallbackMap::FontsNeedUpdate() should make the fallback list invalid.
  EXPECT_FALSE(target->firstChild()->GetLayoutObject()->IsFontFallbackValid());
  GetDocument().GetStyleEngine().InvalidateStyleAndLayoutForFontUpdates();

  // No element is marked for style recalc, since no computed style is changed.
  EXPECT_EQ(kNoStyleChange, target->GetStyleChangeType());
  EXPECT_EQ(kNoStyleChange, reference->GetStyleChangeType());

  // Only elements that had pending custom fonts are marked for relayout.
  EXPECT_TRUE(target->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(reference->GetLayoutObject()->NeedsLayout());

  Compositor().BeginFrame();
  EXPECT_EQ(250 + 10, target->GetBBox().width());
  EXPECT_GT(250 + 10, reference->GetBBox().width());

  main_resource.Finish();
}

TEST_F(FontUpdateInvalidationTest,
       PartialLayoutInvalidationAfterFontFaceDeletion) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <script>
    const face = new FontFace('custom-font',
                              'url(https://example.com/Ahem.woff2)');
    face.load();
    document.fonts.add(face);
    </script>
    <style>
      #target {
        font: 25px/1 custom-font, monospace;
      }
      #reference {
        font: 25px/1 monospace;
      }
    </style>
    <div><span id=target>0123456789</span></div>
    <div><span id=reference>0123456789</div>
  )HTML");

  // First render the page with the custom font
  font_resource.Complete(ReadAhemWoff2());
  test::RunPendingTasks();
  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  Element* reference = GetElementById("reference");

  EXPECT_EQ(250, target->OffsetWidth());
  EXPECT_GT(250, reference->OffsetWidth());

  // Then delete the custom font, and trigger invalidations
  main_resource.Write("<script>document.fonts.delete(face);</script>");
  GetDocument().GetStyleEngine().InvalidateStyleAndLayoutForFontUpdates();

  // No element is marked for style recalc, since no computed style is changed.
  EXPECT_EQ(kNoStyleChange, target->GetStyleChangeType());
  EXPECT_EQ(kNoStyleChange, reference->GetStyleChangeType());

  // Only elements using custom fonts are marked for relayout.
  EXPECT_TRUE(target->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(reference->GetLayoutObject()->NeedsLayout());

  Compositor().BeginFrame();
  EXPECT_GT(250, target->OffsetWidth());
  EXPECT_GT(250, reference->OffsetWidth());

  main_resource.Finish();
}

// https://crbug.com/1092411
TEST_F(FontUpdateInvalidationTest, LayoutInvalidationOnModalDialog) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <dialog><span id=target>0123456789</span></dialog>
    <script>document.querySelector('dialog').showModal();</script>
  )HTML");

  // First render the page without the custom font
  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  EXPECT_GT(250, target->OffsetWidth());

  // Then load the font and invalidate layout
  font_resource.Complete(ReadAhemWoff2());
  GetDocument().GetStyleEngine().InvalidateStyleAndLayoutForFontUpdates();

  // <dialog> descendants should be invalidated
  EXPECT_EQ(kNoStyleChange, target->GetStyleChangeType());
  EXPECT_TRUE(target->GetLayoutObject()->NeedsLayout());

  // <dialog> descendants should be re-rendered with the custom font
  Compositor().BeginFrame();
  EXPECT_EQ(250, target->OffsetWidth());

  main_resource.Finish();
}

TEST_F(FontUpdateInvalidationTest, FallbackBetweenPendingAndLoadedCustomFonts) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest slow_font_resource("https://example.com/nonexist.woff2",
                                           "font/woff2");
  SimSubresourceRequest fast_font_resource("https://example.com/Ahem.woff2",
                                           "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" href="https://example.com/Ahem.woff2" as="font" crossorigin>
    <style>
      @font-face {
        font-family: slow-font;
        src: url(https://example.com/nonexist.woff2) format("woff2");
      }
      @font-face {
        font-family: fast-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
      }
      #target {
        font: 25px/1 slow-font, fast-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
  )HTML");

  fast_font_resource.Complete(ReadAhemWoff2());
  test::RunPendingTasks();

  // While slow-font is pending and fast-font is already available, we should
  // use it to render the page.
  Compositor().BeginFrame();
  Element* target = GetElementById("target");
  DCHECK_EQ(250, target->OffsetWidth());

  slow_font_resource.Complete();

  Compositor().BeginFrame();
  EXPECT_EQ(250, target->OffsetWidth());
}

// https://crrev.com/1397423004
TEST_F(FontUpdateInvalidationTest, NoRedundantLoadingForSegmentedFont) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font2.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        /* We intentionally leave it unmocked, so that the test fails if it
         * attempts to load font1.woff. */
        src: url(https://example.com/font1.woff2) format("woff2");
        unicode-range: 0x00-0xFF;
      }
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/font2.woff2) format("woff2");
        unicode-range: 0x30-0x39; /* '0' to '9' */
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
  )HTML");

  // Trigger frame to start font loading
  Compositor().BeginFrame();
  Element* target = GetElementById("target");
  DCHECK_GT(250, target->OffsetWidth());

  font_resource.Complete(ReadAhemWoff2());

  Compositor().BeginFrame();
  DCHECK_EQ(250, target->OffsetWidth());

  // Test finishes without triggering a redundant load of font1.woff.
}

namespace {

class FontMemoryConsumerNotifier : public base::MemoryConsumerRegistry {
 public:
  using base::MemoryConsumerRegistry::NotifyReleaseMemory;
  using base::MemoryConsumerRegistry::NotifyUpdateMemoryLimit;
};

}  // namespace

// Uses MOCK_TIME so real-time font-display: auto LCP/block timers cannot fire
// under bot load and trigger a general font invalidation before
// font_resource.Complete().
class FontUpdateInvalidationMemoryPurgeTest
    : public FontUpdateInvalidationTest,
      public testing::WithParamInterface<bool> {
 public:
  FontUpdateInvalidationMemoryPurgeTest()
      : FontUpdateInvalidationTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitWithFeatureState(
        kFontCacheReleaseMemoryWithoutClientInvalidation, GetParam());
  }

 protected:
  void TearDown() override {
    FontMemoryConsumerNotifier::NotifyUpdateMemoryLimit(
        &FontGlobalContext::Get(), base::MemoryLimit::Default());
    FontUpdateInvalidationTest::TearDown();
  }

  static void TriggerMemoryRelease(base::MemoryLimit limit) {
    FontGlobalContext& font_ctx = FontGlobalContext::Get();
    FontMemoryConsumerNotifier::NotifyUpdateMemoryLimit(&font_ctx, limit);
    FontMemoryConsumerNotifier::NotifyReleaseMemory(&font_ctx);
    FontMemoryConsumerNotifier::NotifyUpdateMemoryLimit(
        &font_ctx, base::MemoryLimit::Default());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(FontUpdateInvalidationMemoryPurgeTest,
       MemoryPurgePreservesDocumentFontFallbackAndLayout) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
      }
      #webfont {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <div style="font: 16px monospace">
      <span id="target" style="padding-left: 1ch">Hello font purge world</span>
    </div>
    <div><span id="webfont">0123456789</span></div>
  )HTML");
  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  Element* webfont = GetElementById("webfont");
  EXPECT_TRUE(target->firstChild()->GetLayoutObject()->IsFontFallbackValid());
  EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
  EXPECT_EQ(kNoStyleChange, target->GetStyleChangeType());
  EXPECT_GT(250, webfont->OffsetWidth());

  FontDescription unused_desc;
  unused_desc.SetComputedSize(37.0f);
  WeakPersistent<const SimpleFontData> unused_font =
      FontCache::Get().GetLastResortFallbackFont(unused_desc);
  EXPECT_TRUE(unused_font);

  // Before pressure, FontDataCache::strong_reference_lru_ pins `unused_font`
  // across Oilpan GC.
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(unused_font);

  // Above ModeratePressureThreshold(), OnReleaseMemory() is a no-op.
  TriggerMemoryRelease(base::MemoryLimit::NoPressureThreshold());
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(unused_font);
  EXPECT_TRUE(target->firstChild()->GetLayoutObject()->IsFontFallbackValid());
  EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());

  const unsigned style_count_before =
      GetDocument().GetStyleEngine().StyleForElementCount();

  TriggerMemoryRelease(base::MemoryLimit::ModeratePressureThreshold());
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(unused_font);

  TriggerMemoryRelease(base::MemoryLimit::CriticalPressureThreshold());

  if (GetParam()) {
    // Memory purge must NOT mark active document fonts/layout dirty.
    EXPECT_TRUE(target->firstChild()->GetLayoutObject()->IsFontFallbackValid());
    EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
    GetDocument().UpdateStyleAndLayoutTree();
    EXPECT_EQ(kNoStyleChange, target->GetStyleChangeType());
    EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
    EXPECT_EQ(style_count_before,
              GetDocument().GetStyleEngine().StyleForElementCount());

    // Subsequent @font-face loads must still invalidate affected elements.
    font_resource.Complete(ReadAhemWoff2());
    GetDocument().GetStyleEngine().InvalidateStyleAndLayoutForFontUpdates();
    EXPECT_TRUE(webfont->GetLayoutObject()->NeedsLayout());
    EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
    Compositor().BeginFrame();
    EXPECT_EQ(250, webfont->OffsetWidth());

    // Explicit FontCache::Invalidate() (e.g., OS font installation change) MUST
    // still notify FontCacheClient instances.
    const unsigned style_count_before_invalidate =
        GetDocument().GetStyleEngine().StyleForElementCount();
    FontCache::Get().Invalidate();
    EXPECT_FALSE(
        target->firstChild()->GetLayoutObject()->IsFontFallbackValid());
    GetDocument().UpdateStyleAndLayoutTree();
    EXPECT_GT(GetDocument().GetStyleEngine().StyleForElementCount(),
              style_count_before_invalidate);
  } else {
    // Flag-off fallback still takes FontCache::Invalidate().
    EXPECT_FALSE(
        target->firstChild()->GetLayoutObject()->IsFontFallbackValid());
    GetDocument().UpdateStyleAndLayoutTree();
    EXPECT_GT(GetDocument().GetStyleEngine().StyleForElementCount(),
              style_count_before);
    font_resource.Complete(ReadAhemWoff2());
  }

  main_resource.Finish();
}

INSTANTIATE_TEST_SUITE_P(All,
                         FontUpdateInvalidationMemoryPurgeTest,
                         testing::Bool());

}  // namespace blink
