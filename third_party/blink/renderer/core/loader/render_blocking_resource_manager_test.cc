// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/loader/render_blocking_resource_manager.h"

#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/core/css/css_computed_style_declaration.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_shift_tracker.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

class RenderBlockingResourceManagerTest : public SimTest {
 public:
  explicit RenderBlockingResourceManagerTest(
      std::optional<base::test::TaskEnvironment::TimeSource> time_source =
          std::nullopt)
      : SimTest(time_source) {}

  static Vector<char> ReadAhemWoff2() {
    return *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2"));
  }

 protected:
  RenderBlockingResourceManager& GetRenderBlockingResourceManager() {
    return *GetDocument().GetRenderBlockingResourceManager();
  }

  bool HasRenderBlockingResources() {
    return GetRenderBlockingResourceManager().HasRenderBlockingResources();
  }

  void DisableFontPreloadTimeout() {
    GetRenderBlockingResourceManager().DisableFontPreloadTimeoutForTest();
  }
  void SetFontPreloadTimeout(base::TimeDelta timeout) {
    GetRenderBlockingResourceManager().SetFontPreloadTimeoutForTest(timeout);
  }
  bool FontPreloadTimerIsActive() {
    return GetRenderBlockingResourceManager().FontPreloadTimerIsActiveForTest();
  }

  Element* GetTarget() { return GetElementById("target"); }

  const Font& GetTargetFont() {
    return *GetTarget()->GetLayoutObject()->Style().GetFont();
  }
};

TEST_F(RenderBlockingResourceManagerTest, FastFontFinishBeforeBody) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="preload" as="font" type="font/woff2"
            href="https://example.com/font.woff">
  )HTML");

  // Make sure timer doesn't fire in case the test runs slow.
  SetFontPreloadTimeout(base::Seconds(30));

  // Rendering is blocked due to ongoing font preloading.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  font_resource.Complete();
  test::RunPendingTasks();

  // Font preloading no longer blocks renderings. However, rendering is still
  // blocked, as we don't have BODY yet.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  main_resource.Complete("</head><body>some text</body>");

  // Rendering starts after BODY has arrived, as the font was loaded earlier.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());
}

TEST_F(RenderBlockingResourceManagerTest, FastFontFinishAfterBody) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="preload" as="font" type="font/woff2"
            href="https://example.com/font.woff">
  )HTML");

  // Rendering is blocked due to ongoing font preloading.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  main_resource.Complete("</head><body>some text</body>");

  // Rendering is still blocked by font, even if we already have BODY, because
  // the font was *not* loaded earlier.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  font_resource.Complete();
  test::RunPendingTasks();

  // Rendering starts after font preloading has finished.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());
}

TEST_F(RenderBlockingResourceManagerTest, SlowFontTimeoutBeforeBody) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="preload" as="font" type="font/woff2"
            href="https://example.com/font.woff">
  )HTML");

  // Rendering is blocked due to ongoing font preloading.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  GetRenderBlockingResourceManager().FontPreloadingTimerFired(nullptr);

  // Font preloading no longer blocks renderings after the timeout fires.
  // However, rendering is still blocked, as we don't have BODY yet.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  main_resource.Complete("</head><body>some text</body>");

  // Rendering starts after BODY has arrived.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  font_resource.Complete();
}

TEST_F(RenderBlockingResourceManagerTest, SlowFontTimeoutAfterBody) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="preload" as="font" type="font/woff2"
            href="https://example.com/font.woff">
  )HTML");

  // Rendering is blocked due to ongoing font preloading.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  main_resource.Complete("</head><body>some text</body>");

  // Rendering is still blocked by font, even if we already have BODY.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  GetRenderBlockingResourceManager().FontPreloadingTimerFired(nullptr);

  // Rendering starts after we've waited for the font preloading long enough.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  font_resource.Complete();
}

// A trivial test case to verify test setup
TEST_F(RenderBlockingResourceManagerTest, RegularWebFont) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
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
    <span id=target style="position:relative">0123456789</span>
  )HTML");

  // Now rendering has started, as there's no blocking resources.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());

  // Now everything is loaded. The web font should be used in rendering.
  Compositor().BeginFrame().DrawCount();
  EXPECT_EQ(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
}

TEST_F(RenderBlockingResourceManagerTest, OptionalFontWithoutPreloading) {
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
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
    <script>document.fonts.load('25px/1 custom-font');</script>
  )HTML");

  // Now rendering has started, as there's no blocking resources.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());

  // Although the optional web font isn't preloaded, it finished loading before
  // the first time we try to render with it. Therefore it's used.
  Compositor().BeginFrame().Contains(SimCanvas::kText);
  EXPECT_EQ(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest, OptionalFontMissingFirstFrame) {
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
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
  )HTML");

  // Now rendering has started, as there's no blocking resources.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  // We render visible fallback as the 'optional' web font hasn't loaded.
  Compositor().BeginFrame();
  EXPECT_GT(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  font_resource.Complete(ReadAhemWoff2());

  // Since we have rendered fallback for the 'optional' font, even after it
  // finishes loading, we shouldn't use it, as otherwise there's a relayout.
  Compositor().BeginFrame();
  EXPECT_GT(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       OptionalFontForcedLayoutNoLayoutShift) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
    <span>Element to track layout shift when font changes</span>
  )HTML");

  // Now rendering has started, as there's no blocking resources.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  // Force layout update, which lays out target but doesn't paint anything.
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  test::RunPendingTasks();

  EXPECT_GT(250, GetTarget()->OffsetWidth());

  // Can't check ShouldSkipDrawing(), as it calls PaintRequested() on the font.

  font_resource.Complete(ReadAhemWoff2());

  // Even though target has been laid out with a fallback font, we can still
  // relayout with the web font since it hasn't been painted yet, which means
  // relayout and repaint do not cause layout shifting.
  Compositor().BeginFrame();
  test::RunPendingTasks();
  EXPECT_EQ(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
  EXPECT_EQ(0.0, GetDocument().View()->GetLayoutShiftTracker().Score());
}

TEST_F(RenderBlockingResourceManagerTest, OptionalFontRemoveAndReadd) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
  )HTML");

  // Now rendering has started, as there's no blocking resources.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  // The 'optional' web font isn't used, as it didn't finish loading before
  // rendering started. Text is rendered in visible fallback.
  Compositor().BeginFrame().Contains(SimCanvas::kText);
  EXPECT_GT(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  font_resource.Complete(ReadAhemWoff2());

  Element* style = GetDocument().QuerySelector(AtomicString("style"));
  style->remove();
  GetDocument().head()->appendChild(style);

  // After removing and readding the style sheet, we've created a new font face
  // that got loaded immediately from the memory cache. So it can be used.
  Compositor().BeginFrame().Contains(SimCanvas::kText);
  EXPECT_EQ(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
}

TEST_F(RenderBlockingResourceManagerTest, OptionalFontSlowPreloading) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2"
          href="https://example.com/Ahem.woff2" crossorigin>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
  )HTML");

  // Rendering is blocked due to font being preloaded.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  GetRenderBlockingResourceManager().FontPreloadingTimerFired(nullptr);

  // Rendering is unblocked after the font preloading has timed out.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  // First frame renders text with visible fallback, as the 'optional' web font
  // isn't loaded yet, and should be treated as in the failure period.
  Compositor().BeginFrame();
  EXPECT_GT(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  font_resource.Complete(ReadAhemWoff2());

  // The 'optional' web font should not cause relayout even if it finishes
  // loading now.
  Compositor().BeginFrame();
  EXPECT_GT(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
}

TEST_F(RenderBlockingResourceManagerTest, OptionalFontFastPreloading) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2"
          href="https://example.com/Ahem.woff2" crossorigin>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <span id=target>0123456789</span>
  )HTML");

  // Rendering is blocked due to font being preloaded.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  // There are test flakes due to RenderBlockingResourceManager timeout firing
  // before the ResourceFinishObserver gets notified. So we disable the timeout.
  DisableFontPreloadTimeout();

  font_resource.Complete(ReadAhemWoff2());
  test::RunPendingTasks();

  // Rendering is unblocked after the font is preloaded.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  // The 'optional' web font should be used in the first paint.
  Compositor().BeginFrame();
  EXPECT_EQ(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
}

TEST_F(RenderBlockingResourceManagerTest, OptionalFontSlowImperativeLoad) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <script>
    document.fonts.load('25px/1 custom-font');
    </script>
    <span id=target>0123456789</span>
  )HTML");

  // Rendering is blocked due to font being loaded via JavaScript API.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  GetRenderBlockingResourceManager().FontPreloadingTimerFired(nullptr);

  // Rendering is unblocked after the font preloading has timed out.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  // First frame renders text with visible fallback, as the 'optional' web font
  // isn't loaded yet, and should be treated as in the failure period.
  Compositor().BeginFrame();
  EXPECT_GT(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  font_resource.Complete(ReadAhemWoff2());

  // The 'optional' web font should not cause relayout even if it finishes
  // loading now.
  Compositor().BeginFrame();
  EXPECT_GT(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
}

TEST_F(RenderBlockingResourceManagerTest, OptionalFontFastImperativeLoad) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
        font-display: optional;
      }
      #target {
        font: 25px/1 custom-font, monospace;
      }
    </style>
    <script>
    document.fonts.load('25px/1 custom-font');
    </script>
    <span id=target>0123456789</span>
  )HTML");

  // Make sure timer doesn't fire in case the test runs slow.
  SetFontPreloadTimeout(base::Seconds(30));

  // Rendering is blocked due to font being preloaded.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());
  EXPECT_TRUE(HasRenderBlockingResources());

  font_resource.Complete(ReadAhemWoff2());
  test::RunPendingTasks();

  // Rendering is unblocked after the font is preloaded.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  EXPECT_FALSE(HasRenderBlockingResources());

  // The 'optional' web font should be used in the first paint.
  Compositor().BeginFrame();
  EXPECT_EQ(250, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
}

TEST_F(RenderBlockingResourceManagerTest, ScriptInsertedBodyUnblocksRendering) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest style_resource("https://example.com/sheet.css",
                                       "text/css");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <link rel="stylesheet" href="sheet.css">
  )HTML");

  Element* body = GetDocument().CreateElementForBinding(AtomicString("body"));
  GetDocument().setBody(To<HTMLElement>(body), ASSERT_NO_EXCEPTION);

  // Rendering should be blocked by the pending stylesheet.
  EXPECT_TRUE(GetDocument().body());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  style_resource.Complete("body { width: 100px; }");

  // Rendering should be unblocked as all render-blocking resources are loaded
  // and there is a body, even though it's not inserted by parser.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
  Compositor().BeginFrame();
  EXPECT_EQ(100, GetDocument().body()->OffsetWidth());

  main_resource.Finish();
}

// https://crbug.com/1308083
TEST_F(RenderBlockingResourceManagerTest, ParserBlockingScriptBeforeFont) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");
  SimSubresourceRequest script_resource("https://example.com/script.js",
                                        "application/javascript");

  LoadURL("https://example.com");

  // Make sure timer doesn't fire in case the test runs slow.
  SetFontPreloadTimeout(base::Seconds(30));

  main_resource.Complete(R"HTML(
    <!doctype html>
    <script src="script.js"></script>
    <link rel="preload" as="font" type="font/woff2"
          href="font.woff2" crossorigin>
    <div>
      Lorem ipsum
    </div>
  )HTML");

  // Rendering is still blocked.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  // Parser is blocked by the synchronous script, so <link> isn't inserted yet.
  EXPECT_FALSE(GetDocument().QuerySelector(AtomicString("link")));

  // Preload scanner should have started font preloading and also the timer.
  // This should happen before the parser sets up the preload link element.
  EXPECT_TRUE(FontPreloadTimerIsActive());

  script_resource.Complete();
  font_resource.Complete();
}

TEST_F(RenderBlockingResourceManagerTest, PausedPageBlocksFontLoading) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");
  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/font.woff2) format("woff2");
      }
      #target {
        font-size: 10px;
        position:relative;
      }
      @media print {
        #target {
            font: 25px/1 custom-font, monospace;
        }
      }
    </style>
    <span id=target style="">0123456789</span>
  )HTML");

  auto expected_web_font_width = 250;

  Compositor().BeginFrame();
  auto original_width = GetTarget()->OffsetWidth();
  EXPECT_GT(expected_web_font_width, original_width);
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  {
    // The "custom-font" has not loaded yet.
    // Print and apply "font: 25px/1 custom-font, monospace" to #target.
    GetDocument().GetFrame()->StartPrinting(
        WebPrintParams(gfx::SizeF(300, 400)));

    Compositor().BeginFrame();
    auto fallback_font_width = GetTarget()->OffsetWidth();
    // The font size is changed from 10px to 25px.
    EXPECT_GT(fallback_font_width, original_width);
    // The web font has not applied yet.
    EXPECT_GT(expected_web_font_width, fallback_font_width);
    // The font won't load until the page is resumed, it should render with the
    // fallback font to avoid invisible text.
    EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
    GetDocument().GetFrame()->EndPrinting();
  }

  Compositor().BeginFrame();
  // The font size is changed back to 10px.
  EXPECT_EQ(original_width, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  // Simulate the font resource being fully loaded after the page resumes.
  font_resource.Complete(ReadAhemWoff2());
  Compositor().BeginFrame();
  EXPECT_EQ(original_width, GetTarget()->OffsetWidth());
  EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());

  {
    // The "custom-font" has loaded now.
    // Print and apply again "font: 25px/1 custom-font, monospace" to #target.
    GetDocument().GetFrame()->StartPrinting(
        WebPrintParams(gfx::SizeF(300, 400)));

    Compositor().BeginFrame();
    // Now that the web font has loaded, it should be used.
    EXPECT_EQ(expected_web_font_width, GetTarget()->OffsetWidth());
    EXPECT_FALSE(GetTargetFont().ShouldSkipDrawing());
    GetDocument().GetFrame()->EndPrinting();
  }
}

namespace {

constexpr base::TimeDelta kMaxBlockingTime = base::Milliseconds(1500);
constexpr base::TimeDelta kMaxFCPDelay = base::Milliseconds(100);

}  // namespace

class RenderBlockingFontTest : public RenderBlockingResourceManagerTest {
 public:
  RenderBlockingFontTest()
      : RenderBlockingResourceManagerTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(RenderBlockingFontTest, FastFontPreloadWithoutOtherBlockingResources) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2" crossorigin
          href="https://example.com/font.woff2">
    Body Content
  )HTML");

  // Rendering is blocked by font.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());
  test::RunPendingTasks();

  // Rendering is unblocked after font preload finishes.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
}

TEST_F(RenderBlockingFontTest, SlowFontPreloadWithoutOtherBlockingResources) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2" crossorigin
          href="https://example.com/font.woff2">
    Body Content
  )HTML");

  // Rendering is blocked by font.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  // Wait until we've delayed FCP for the max allowed amount of time, and the
  // relevant timeout fires.
  test::RunDelayedTasks(kMaxFCPDelay);

  // Rendering is unblocked as max FCP delay is reached.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());
}

TEST_F(RenderBlockingFontTest,
       SlowFontPreloadAndSlowBodyWithoutOtherBlockingResources) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");
  main_resource.Write(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2" crossorigin
          href="https://example.com/font.woff2">
  )HTML");

  // Rendering is blocked by font.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  // Wait until we've blocked rendering for the max allowed amount of time since
  // navigation, and the relevant timeout fires.
  test::RunDelayedTasks(kMaxBlockingTime);

  // The font preload is no longer render-blocking, but Rendering is still
  // blocked because the document has no body.
  EXPECT_FALSE(GetRenderBlockingResourceManager().HasRenderBlockingFonts());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  main_resource.Complete("Body Content");

  // Rendering is unblocked after body is inserted.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());
}

TEST_F(RenderBlockingFontTest, FastFontPreloadWithOtherBlockingResources) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");
  SimSubresourceRequest css_resource("https://example.com/style.css",
                                     "text/css");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2" crossorigin
          href="https://example.com/font.woff2">
    <link rel="stylesheet" href="https://example.com/style.css">
    Body Content
  )HTML");

  font_resource.Complete(ReadAhemWoff2());
  test::RunPendingTasks();

  // Rendering is still blocked by the style sheet.
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  css_resource.Complete("body { color: red; }");
  test::RunPendingTasks();

  // Rendering is unblocked after all resources are loaded.
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
}

TEST_F(RenderBlockingFontTest, FontPreloadExceedingMaxBlockingTime) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");
  SimSubresourceRequest css_resource("https://example.com/style.css",
                                     "text/css");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2" crossorigin
          href="https://example.com/font.woff2">
    <link rel="stylesheet" href="https://example.com/style.css">
    Body Content
  )HTML");

  // Wait until we've blocked rendering for the max allowed amount of time since
  // navigation, and the relevant timeout fires.
  test::RunDelayedTasks(kMaxBlockingTime);

  // The font preload is no longer render-blocking, but we still have a
  // render-blocking style sheet.
  EXPECT_FALSE(GetRenderBlockingResourceManager().HasRenderBlockingFonts());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  css_resource.Complete("body { color: red; }");
  test::RunPendingTasks();

  // Rendering is unblocked after the style sheet is loaded.
  EXPECT_FALSE(GetRenderBlockingResourceManager().HasRenderBlockingFonts());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());
}

TEST_F(RenderBlockingFontTest, FontPreloadExceedingMaxFCPDelay) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");
  SimSubresourceRequest css_resource("https://example.com/style.css",
                                     "text/css");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2" crossorigin
          href="https://example.com/font.woff2">
    <link rel="stylesheet" href="https://example.com/style.css">
    Body Content
  )HTML");

  css_resource.Complete("body { color: red; }");
  test::RunPendingTasks();

  // Now the font is the only render-blocking resource, and rendering would have
  // started without the font.
  EXPECT_TRUE(GetRenderBlockingResourceManager().HasRenderBlockingFonts());
  EXPECT_FALSE(
      GetRenderBlockingResourceManager().HasNonFontRenderBlockingResources());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  test::RunDelayedTasks(kMaxFCPDelay);

  // After delaying FCP for the max allowed time, the font is no longer
  // render-blocking.
  EXPECT_FALSE(GetRenderBlockingResourceManager().HasRenderBlockingFonts());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());
}

TEST_F(RenderBlockingFontTest, FontPreloadExceedingBothLimits) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest font_resource("https://example.com/font.woff2",
                                      "font/woff2");
  SimSubresourceRequest css_resource("https://example.com/style.css",
                                     "text/css");

  LoadURL("https://example.com");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <link rel="preload" as="font" type="font/woff2" crossorigin
          href="https://example.com/font.woff2">
    <link rel="stylesheet" href="https://example.com/style.css">
    Body Content
  )HTML");

  css_resource.Complete("body { color: red; }");

  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  test::RunDelayedTasks(kMaxFCPDelay);
  test::RunDelayedTasks(kMaxBlockingTime);

  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  font_resource.Complete(ReadAhemWoff2());
}

TEST_F(RenderBlockingResourceManagerTest,
       FontReadyPromiseResolvesWhileRenderThrottled) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest iframe_resource("https://cross-origin.com/", "text/html");
  SimSubresourceRequest font_resource("https://cross-origin.com/font.woff2",
                                      "font/woff2");

  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <iframe sandbox="allow-scripts" src="https://cross-origin.com/"></iframe>
    <div style='height: 200vh'></div>
  )HTML");

  iframe_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url(font.woff2) format("woff2");
      }
      div {
        font-family: custom-font;
      }
    </style>
    <div>text</div>
    <script>
      var promise_resolved = false;
      document.fonts.ready.then(() => {
        promise_resolved = true;
      });
    </script>
  )HTML");

  Compositor().BeginFrame();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().QuerySelector(AtomicString("iframe")));
  LocalFrame* iframe_frame = To<LocalFrame>(iframe_element->ContentFrame());
  LocalFrameView* iframe_view = iframe_frame->View();

  // Scroll the iframe out of view; iframe rendering should become throttled.
  GetDocument().domWindow()->scrollByForTesting(
      0, GetDocument().View()->Size().height());
  GetDocument().View()->ScheduleAnimation();
  Compositor().BeginFrame();
  ASSERT_TRUE(iframe_view->CanThrottleRendering());

  // Complete load of the font resource; this will schedule
  // FireDoneEventIfPossible via PostTask.
  font_resource.Complete(ReadAhemWoff2());

  // Dirty layout; this is equivalent to JS:
  //   div.style.height = "2rem"; getComputedStyle(div).color;
  Element* iframe_div =
      iframe_frame->GetDocument()->QuerySelector(AtomicString("div"));
  iframe_div->SetInlineStyleProperty(CSSPropertyID::kHeight, "2rem");
  MakeGarbageCollected<CSSComputedStyleDeclaration>(iframe_div)
      ->GetPropertyCSSValue(CSSPropertyID::kColor);

  // Iframe is throttled, layout should remain dirty after BeginFrame().
  Compositor().BeginFrame();
  ASSERT_TRUE(iframe_view->NeedsLayout());

  // Even with dirty layout, we should still resolve `document.fonts.ready`.
  test::RunPendingTasks();
  v8::HandleScope scope(iframe_frame->DomWindow()->GetIsolate());
  EXPECT_TRUE(WebLocalFrameImpl::FromFrame(iframe_frame)
                  ->ExecuteScriptAndReturnValue(
                      WebScriptSource(WebString::FromAscii("promise_resolved")))
                  ->IsTrue());
}

TEST_F(RenderBlockingResourceManagerTest,
       RenderBlockingAttributeTargetingIframeUseCounter) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <head>
      <link rel="expect" href="#target-iframe" blocking="render">
    </head>
    <body>
      <iframe id="target-iframe"></iframe>
    </body>
  )HTML");

  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kRenderBlockingAttributeTargetingFrameOwner));
}

TEST_F(RenderBlockingResourceManagerTest,
       RenderBlockingAttributeTargetingObjectUseCounter) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <head>
      <link rel="expect" href="#target-object" blocking="render">
    </head>
    <body>
      <object id="target-object"></object>
    </body>
  )HTML");

  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kRenderBlockingAttributeTargetingFrameOwner));
}

TEST_F(RenderBlockingResourceManagerTest,
       RenderBlockingAttributeUntargetedIframeWithIdDoesNotCount) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  // The order matters here: the untargeted iframe must be parsed before
  // #target-div so that the expect link is still pending when the iframe
  // finishes parsing, verifying that we only count elements actually targeted
  // by a link.
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <head>
      <link rel="expect" href="#target-div" blocking="render">
    </head>
    <body>
      <iframe id="unrelated-iframe"></iframe>
      <div id="target-div"></div>
    </body>
  )HTML");

  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kRenderBlockingAttributeTargetingFrameOwner));
}

TEST_F(RenderBlockingResourceManagerTest,
       RenderBlockingAttributeTargetingNonFrameOwnerDoesNotCount) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <head>
      <link rel="expect" href="#target-div" blocking="render">
    </head>
    <body>
      <div id="target-div"></div>
    </body>
  )HTML");

  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kRenderBlockingAttributeTargetingFrameOwner));
}

TEST_F(RenderBlockingResourceManagerTest,
       RenderBlockingAttributeTargetingScriptInsertedIframeUseCounter) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <head>
      <link rel="expect" href="#target-iframe" blocking="render">
    </head>
    <body>
      <script>
        const iframe = document.createElement('iframe');
        iframe.id = 'target-iframe';
        document.body.appendChild(iframe);
      </script>
    </body>
  )HTML");

  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kRenderBlockingAttributeTargetingFrameOwner));
}

TEST_F(RenderBlockingResourceManagerTest,
       RenderBlockingAttributeTargetingIframeIdSetAfterInsertionUseCounter) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <head>
      <link rel="expect" href="#target-iframe" blocking="render">
    </head>
    <body>
      <script>
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.id = 'target-iframe';
      </script>
    </body>
  )HTML");

  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kRenderBlockingAttributeTargetingFrameOwner));
}

TEST_F(RenderBlockingResourceManagerTest,
       RenderBlockingAttributeTargetingIframeUrlEscapedIdUseCounter) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  // The link's href is URL-escaped, so the iframe is matched against the
  // URL-escaped target fragment.
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <head>
      <meta charset="utf-8">
      <link rel="expect" href="#caf%C3%A9" blocking="render">
    </head>
    <body>
      <iframe id="caf&#xE9;"></iframe>
    </body>
  )HTML");

  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kRenderBlockingAttributeTargetingFrameOwner));
}

TEST_F(RenderBlockingResourceManagerTest,
       AbsenceOfBlockingDoesNotDeferFramesUntilCompleteDocumentParsed) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!DOCTYPE html>
    <head>
      <script>
        requestAnimationFrame(() => {
          document.documentElement.setAttribute(
              'data-raf-fired-before-last',
              document.getElementById('last') ? 'false' : 'true');
        });
      </script>
    </head>
    <body>
      <div id="first"></div>
  )HTML");

  EXPECT_FALSE(HasRenderBlockingResources());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  Compositor().BeginFrame();
  EXPECT_EQ(GetDocument().documentElement()->getAttribute(
                AtomicString("data-raf-fired-before-last")),
            "true");

  main_resource.Complete(R"HTML(
      <div id="last"></div>
    </body>
  )HTML");
  EXPECT_TRUE(GetDocument().getElementById(AtomicString("last")));
}

// https://crbug.com/403162503
TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkUnblockedByScriptInsertedElement) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
  )HTML");

  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  MainFrame().ExecuteScript(WebScriptSource(WebString::FromAscii(R"JS(
    const div = document.createElement('div');
    div.id = 'target-id';
    document.body.appendChild(div);
  )JS")));

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkUnblockedByElementInsertedByParserBlockingScript) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <script>
        const div = document.createElement('div');
        div.id = 'target-id';
        document.body.appendChild(div);
      </script>
      <p>after</p>
  )HTML");

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkStaysSatisfiedAfterTargetIdChanges) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <script>
        const div = document.createElement('div');
        div.id = 'target-id';
        document.body.appendChild(div);
        div.id = 'other-id';
      </script>
      <p>after</p>
  )HTML");

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkWaitsForFirstElementWithDuplicateId) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <div id="target-id"><span id="target-id"></span>
  )HTML");

  // The link indicates the first element with the id, which is still open,
  // even though a later element with the same id is complete.
  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  main_resource.Write("</div><p>after</p>");

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkWaitsForEndTagOfParserInsertedElement) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <div id="target-id"><span>child</span>
  )HTML");

  // The target is in the document but still open, so it keeps blocking.
  EXPECT_TRUE(GetElementById("target-id"));
  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  main_resource.Write("</div><p>after</p>");

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkFollowsTargetWhenEarlierDuplicateIdChanges) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <div id="target-id"><span id="target-id"></span>
  )HTML");

  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());

  // Once the open element gives up the id, the link indicates the complete
  // one.
  MainFrame().ExecuteScript(WebScriptSource(
      WebString::FromAscii("document.querySelector('div').id = 'other-id';")));

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkFollowsTargetWhenEarlierDuplicateIdRemoved) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <section>
        <div id="target-id">open
  )HTML");

  // Insert a complete sibling after <section> with the same id, then remove the
  // open <div> so the complete sibling becomes the indicated element.
  MainFrame().ExecuteScript(WebScriptSource(WebString::FromAscii(R"JS(
    const span = document.createElement('span');
    span.id = 'target-id';
    document.body.appendChild(span);
  )JS")));
  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());

  MainFrame().ExecuteScript(WebScriptSource(
      WebString::FromAscii("document.querySelector('div').remove();")));

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkFollowsTargetWhenEarlierDuplicateNamedAnchorRemoved) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-name" blocking="render">
    </head>
    <body>
      <section>
        <a name="target-name">open
  )HTML");

  MainFrame().ExecuteScript(WebScriptSource(WebString::FromAscii(R"JS(
    const second = document.createElement('a');
    second.name = 'target-name';
    document.body.appendChild(second);
  )JS")));
  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());

  MainFrame().ExecuteScript(WebScriptSource(
      WebString::FromAscii("document.querySelector('a').remove();")));

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkUnblockedWhenAdoptionAgencyReplacesTarget) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <b><i id="target-id"><p>text
  )HTML");

  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  // The misnested end tag makes the parser replace <i> on the stack of open
  // elements with a clone, so the original is no longer being parsed.
  main_resource.Write("</b>after");

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkDoesNotBlockOnElementInsertedBeforeLink) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <script>
        const meta = document.createElement('meta');
        meta.id = 'target-id';
        document.head.appendChild(meta);
      </script>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
  )HTML");

  EXPECT_TRUE(GetElementById("target-id"));
  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest, ExpectLinkIgnoresAreaName) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#target-name" blocking="render">
    </head>
    <body>
      <map><area name="target-name"></map>
      <p>after</p>
  )HTML");

  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  main_resource.Write("<a name=\"target-name\"></a><p>after</p>");

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkIdMatchIsCaseSensitiveInQuirksMode) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  // No doctype, so the document is in quirks mode.
  main_resource.Write(R"HTML(
    <head>
      <link rel="expect" href="#target-id" blocking="render">
    </head>
    <body>
      <div id="first"></div>
  )HTML");
  ASSERT_TRUE(GetDocument().InQuirksMode());

  MainFrame().ExecuteScript(WebScriptSource(WebString::FromAscii(
      "document.getElementById('first').id = 'TARGET-ID';")));

  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  MainFrame().ExecuteScript(WebScriptSource(WebString::FromAscii(
      "document.getElementById('TARGET-ID').id = 'target-id';")));

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkUnblockedByNonCanonicalPercentEncodedHref) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <meta charset="utf-8">
      <link rel="expect" href="#%74arget" blocking="render">
      <link rel="expect" href="#caf%c3%a9" blocking="render">
    </head>
    <body>
      <div id="target"></div>
  )HTML");

  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  main_resource.Write("<div id=\"caf&#xE9;\"></div>");

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();
}

TEST_F(RenderBlockingResourceManagerTest,
       ExpectLinkBlocksUntilParseEndForEmptyFragment) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Write(R"HTML(
    <!doctype html>
    <head>
      <link rel="expect" href="#" blocking="render">
    </head>
    <body>
      <div id="content"></div>
  )HTML");

  EXPECT_TRUE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  main_resource.Finish();

  EXPECT_FALSE(GetDocument().HasRenderBlockingExpectLinkElements());
  EXPECT_FALSE(Compositor().DeferMainFrameUpdate());
}

}  // namespace blink
