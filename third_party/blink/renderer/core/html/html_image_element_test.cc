// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_image_element.h"

#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/graphics/bitmap_image.h"
#include "third_party/blink/renderer/platform/heap/process_heap.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-microtask-queue.h"

namespace blink {

class HTMLImageElementTest : public PageTestBase {
 protected:
  static constexpr int kViewportWidth = 500;
  static constexpr int kViewportHeight = 600;

  void SetUp() override {
    PageTestBase::SetUp(gfx::Size(kViewportWidth, kViewportHeight));
  }
};

// Instantiate class constants. Not needed after C++17.
constexpr int HTMLImageElementTest::kViewportWidth;
constexpr int HTMLImageElementTest::kViewportHeight;

TEST_F(HTMLImageElementTest, width) {
  auto* image = MakeGarbageCollected<HTMLImageElement>(GetDocument());
  image->setAttribute(html_names::kWidthAttr, AtomicString("400"));
  // TODO(yoav): `width` does not impact resourceWidth until we resolve
  // https://github.com/ResponsiveImagesCG/picture-element/issues/268
  EXPECT_EQ(std::nullopt, image->GetResourceWidth());
  image->setAttribute(html_names::kSizesAttr, AtomicString("100vw"));
  EXPECT_EQ(500, image->GetResourceWidth());
}

TEST_F(HTMLImageElementTest, sourceSize) {
  auto* image = MakeGarbageCollected<HTMLImageElement>(GetDocument());
  image->setAttribute(html_names::kWidthAttr, AtomicString("400"));
  EXPECT_EQ(kViewportWidth, image->SourceSize(*image).width);
  image->setAttribute(html_names::kSizesAttr, AtomicString("50vw"));
  EXPECT_EQ(250, image->SourceSize(*image).width);
}

TEST_F(HTMLImageElementTest, ResourceWidthWithPicture) {
  SetBodyInnerHTML(R"HTML(
    <picture>
      <source srcset="a.png" sizes="auto"/>
      <img id="i" width="5" height="5" src="b.png" loading="lazy" sizes="auto"/>
    </picture>
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_NE(image, nullptr);
  EXPECT_EQ(*image->GetResourceWidth(), 5);
}

TEST_F(HTMLImageElementTest, ResourceWidthWithPictureContainingScripts) {
  SetBodyInnerHTML(R"HTML(
    <picture>
      <source srcset="a.png" sizes="auto"/>
      <script></script>
      <img id="i" width="5" height="5" src="b.png" loading="lazy" sizes="auto"/>
      <script></script>
    </picture>
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_NE(image, nullptr);
  EXPECT_EQ(*image->GetResourceWidth(), 5);
}

TEST_F(HTMLImageElementTest, DimensionAttributeChangeUpdatesSelectedSource) {
  SetBodyInnerHTML(R"HTML(
    <img id="i" style="width: 10px; height: 100px; object-fit: cover;"
         loading="lazy" sizes="auto" width="1" height="100"
         srcset="small.png 50w, large.png 200w">
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_NE(image, nullptr);
  EXPECT_EQ("small.png", image->ImageSourceURL());

  image->setAttribute(html_names::kHeightAttr, AtomicString("1"));
  EXPECT_EQ("large.png", image->ImageSourceURL());
}

TEST_F(HTMLImageElementTest,
       PictureSourceDimensionAttributeChangeUpdatesSelectedSource) {
  SetBodyInnerHTML(R"HTML(
    <picture>
      <source id="s" width="1" height="100"
              srcset="small.png 50w, large.png 200w">
      <img id="i" style="width: 10px; height: 100px; object-fit: cover;"
           loading="lazy" sizes="auto">
    </picture>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  Element* source = GetElementById("s");
  ASSERT_NE(image, nullptr);
  ASSERT_NE(source, nullptr);
  EXPECT_EQ("small.png", image->ImageSourceURL());

  source->setAttribute(html_names::kHeightAttr, AtomicString("1"));
  EXPECT_EQ("large.png", image->ImageSourceURL());
}

TEST_F(
    HTMLImageElementTest,
    DimensionAttributeChangeWithSameSelectedSourcePreservesLayoutDisposition) {
  SetBodyInnerHTML(R"HTML(
    <img id="i" width="100"
         srcset="small.png 50w, large.png 200w" sizes="50px">
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_NE(image, nullptr);
  EXPECT_EQ("small.png", image->ImageSourceURL());
  EXPECT_TRUE(image->IsPrimaryContent());
  EXPECT_EQ(image->UserAgentShadowRoot(), nullptr);
  EXPECT_EQ(100u, image->width());

  // Changing `width` when `sizes` is a fixed length does not change the
  // selected source URL (`best_fit_image_url_ == old_url`). This must not
  // reset the layout disposition to fallback content or reattach the layout
  // object.
  image->setAttribute(html_names::kWidthAttr, AtomicString("200"));
  EXPECT_EQ("small.png", image->ImageSourceURL());
  EXPECT_FALSE(image->NeedsReattachLayoutTree());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(image->IsPrimaryContent());
  EXPECT_EQ(image->UserAgentShadowRoot(), nullptr);
  EXPECT_EQ(200u, image->width());
}

TEST_F(HTMLImageElementTest, BeforeAfterOnlyForFallbackContent) {
  SetBodyInnerHTML(R"HTML(
    <style>
      img::before { content: "before"; }
      img::after { content: "after"; }
    </style>
    <img id="i" src="image.png" alt="alt">
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_TRUE(image->IsPrimaryContent());
  EXPECT_FALSE(image->GetPseudoElement(kPseudoIdBefore));
  EXPECT_FALSE(image->GetPseudoElement(kPseudoIdAfter));
  // getComputedStyle() still resolves the style from the rules.
  const ComputedStyle* before_style =
      image->EnsureComputedStyle(kPseudoIdBefore);
  ASSERT_TRUE(before_style);
  EXPECT_TRUE(before_style->GetContentData());

  image->EnsureCollapsedOrFallbackContent();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(image->IsPrimaryContent());
  ASSERT_FALSE(image->IsCollapsed());
  PseudoElement* before = image->GetPseudoElement(kPseudoIdBefore);
  PseudoElement* after = image->GetPseudoElement(kPseudoIdAfter);
  ASSERT_TRUE(before);
  ASSERT_TRUE(after);
  EXPECT_TRUE(before->GetLayoutObject());
  EXPECT_TRUE(after->GetLayoutObject());

  image->EnsurePrimaryContent();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(image->GetPseudoElement(kPseudoIdBefore));
  EXPECT_FALSE(image->GetPseudoElement(kPseudoIdAfter));
}

TEST_F(HTMLImageElementTest, BeforeAfterForPrimaryContentWithoutSkip) {
  ScopedSkipImageBeforeAfterForPrimaryContentForTest skip_before_after(false);
  SetBodyInnerHTML(R"HTML(
    <style>
      img::before { content: "before"; }
      img::after { content: "after"; }
    </style>
    <img id="i" src="image.png" alt="alt">
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_TRUE(image->IsPrimaryContent());
  EXPECT_TRUE(image->GetPseudoElement(kPseudoIdBefore));
  EXPECT_TRUE(image->GetPseudoElement(kPseudoIdAfter));
}

// The default `ChromeClient::RequestDecode()` runs its callback synchronously
// with failure, which erases the request from `ImageLoader::decode_requests_`
// while the requests are being dispatched.
TEST_F(HTMLImageElementTest, DecodeWithSynchronousRequestDecodeFailure) {
  GetDocument().GetSettings()->SetLoadsImagesAutomatically(true);
  SetBodyInnerHTML(R"HTML(
    <img id="i" src="data:image/gif;base64,R0lGODlhAQABAIAAAP///////yH5BAEKAAEALAAAAAABAAEAAAICTAEAOw==">
  )HTML");
  test::RunPendingTasks();
  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_TRUE(image->complete());

  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  ScriptPromiseTester tester1(script_state,
                              image->decode(script_state, ASSERT_NO_EXCEPTION));
  ScriptPromiseTester tester2(script_state,
                              image->decode(script_state, ASSERT_NO_EXCEPTION));
  tester1.WaitUntilSettled();
  tester2.WaitUntilSettled();
  EXPECT_TRUE(tester1.IsRejected());
  EXPECT_TRUE(tester2.IsRejected());
}

using HTMLImageElementSimTest = SimTest;

// Regression test for crbug.com/593846519 when `ImageDecodeSettleInTask` is
// disabled: re-entrant `decode()` during synchronous rejection in
// `RejectPendingDecodes()` must not invalidate `decode_requests_` iterators.
TEST_F(HTMLImageElementSimTest, ReentrantDecodeInRejectPendingDecodes) {
  ScopedImageDecodeSettleInTaskForTest disable_async(false);
  const bool was_enabled = ProcessHeap::IsHeapVectorPromptlyFreeEnabled();
  ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting(true);
  base::ScopedClosureRunner restore_promptly_free(base::BindOnce(
      &ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting, was_enabled));

  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest slow_image("https://example.com/slow.png", "image/png");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <img src="https://example.com/slow.png">
    <img id="i" src="https://example.com/slow.png">
  )HTML");
  test::RunPendingTasks();

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("i"));
  ASSERT_FALSE(image->complete());

  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();

  ScriptPromiseTester tester1(script_state,
                              image->decode(script_state, ASSERT_NO_EXCEPTION));
  ScriptPromiseTester tester2(script_state,
                              image->decode(script_state, ASSERT_NO_EXCEPTION));
  // Advance decode requests from kPendingMicrotask to kPendingLoad while
  // slow.png is still loading.
  script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(isolate);

  struct HookState {
    STACK_ALLOCATED();

   public:
    HTMLImageElement* image = nullptr;
    ScriptState* script_state = nullptr;
    bool triggered = false;
  };
  static HookState* g_hook_state = nullptr;
  HookState hook_state;
  hook_state.image = image;
  hook_state.script_state = script_state;
  g_hook_state = &hook_state;
  base::ScopedClosureRunner clear_hook(base::BindOnce(
      [](v8::Isolate* isolate) {
        isolate->SetPromiseHook(nullptr);
        g_hook_state = nullptr;
      },
      isolate));
  isolate->SetPromiseHook([](v8::PromiseHookType type, v8::Local<v8::Promise>,
                             v8::Local<v8::Value>) {
    if (type != v8::PromiseHookType::kResolve || !g_hook_state ||
        g_hook_state->triggered) {
      return;
    }
    g_hook_state->triggered = true;
    for (int i = 0; i < 16; ++i) {
      g_hook_state->image->decode(g_hook_state->script_state,
                                  ASSERT_NO_EXCEPTION);
    }
  });

  image->setAttribute(
      html_names::kSrcAttr,
      AtomicString(
          "data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg'/>"));
  tester1.WaitUntilSettled();
  tester2.WaitUntilSettled();
  slow_image.Complete();

  EXPECT_TRUE(hook_state.triggered);
  EXPECT_TRUE(tester1.IsRejected());
  EXPECT_TRUE(tester2.IsRejected());
}

TEST_F(HTMLImageElementSimTest, OnloadTransparentPlaceholderImage) {
  SimRequest main_resource("http://example.com/index.html", "text/html");
  LoadURL("http://example.com/index.html");
  main_resource.Complete(R"(
    <body onload='console.log("main body onload");'>
      <img src="data:image/gif;base64,R0lGODlhAQABAIAAAP///////yH5BAEKAAEALAAAAAABAAEAAAICTAEAOw=="
           onload='console.log("image element onload");'>
    </body>)");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  // Ensure that both body and image are successfully loaded.
  EXPECT_TRUE(ConsoleMessages().Contains("main body onload"));
  EXPECT_TRUE(ConsoleMessages().Contains("image element onload"));
}

TEST_F(HTMLImageElementSimTest, CurrentSrcForTransparentPlaceholderImage) {
  const String image_source =
      "data:image/gif;base64,R0lGODlhAQABAIAAAP///////"
      "yH5BAEKAAEALAAAAAABAAEAAAICTAEAOw==";

  SimRequest main_resource("http://example.com/index.html", "text/html");
  LoadURL("http://example.com/index.html");
  main_resource.Complete(R"(
    <img id="myimg" src=)" +
                         image_source + R"(>
    <script>
      console.log(myimg.currentSrc);
    </script>)");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  // Ensure that currentSrc is correctly set as the image source.
  EXPECT_TRUE(ConsoleMessages().Contains(image_source));
}

TEST_F(HTMLImageElementSimTest, ResetAnimationForBitmapImage) {
  ScopedSvgImageAnimationResetForTest enable_svg_reset(true);

  SimRequest main_resource("http://example.com/index.html", "text/html");
  SimRequest image_resource("http://example.com/animated-10color.gif",
                            "image/gif");
  LoadURL("http://example.com/index.html");
  main_resource.Complete(R"(
    <body>
      <img id="gif" src="animated-10color.gif">
    </body>
  )");

  test::RunPendingTasks();

  std::optional<Vector<char>> data = test::ReadFromFile(
      test::BlinkWebTestsImagesTestDataPath("animated-10color.gif"));
  ASSERT_TRUE(data && data->size());
  image_resource.Complete(*data);

  // Run pending tasks to let the image resource load and dirty layout.
  test::RunPendingTasks();

  HTMLImageElement* image_element = To<HTMLImageElement>(GetElementById("gif"));
  ASSERT_NE(image_element, nullptr);
  ASSERT_TRUE(image_element->CachedImage());
  ASSERT_TRUE(image_element->CachedImage()->HasImage());

  Image* image = image_element->CachedImage()->GetImage();
  ASSERT_TRUE(image);
  auto* bitmap_image = DynamicTo<BitmapImage>(image);
  ASSERT_TRUE(bitmap_image);

  // Get the initial reset animation sequence ID.
  PaintImage initial_paint_image = bitmap_image->PaintImageForCurrentFrame();
  PaintImage::AnimationSequenceId initial_seq =
      initial_paint_image.reset_animation_sequence_id();

  // Clone the image element and insert it into the document.
  HTMLImageElement* cloned_element =
      To<HTMLImageElement>(image_element->cloneNode(true));
  GetDocument().body()->AppendChild(cloned_element);

  // Let loading and resource updates complete.
  test::RunPendingTasks();

  // Ensure that the clone's loading did NOT reset the original/shared bitmap
  // image's timeline.
  PaintImage final_paint_image = bitmap_image->PaintImageForCurrentFrame();
  EXPECT_EQ(final_paint_image.reset_animation_sequence_id(), initial_seq);
}

class HTMLImageElementSimMockTimeTest : public SimTest {
 protected:
  HTMLImageElementSimMockTimeTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(HTMLImageElementSimMockTimeTest, LoadEventQueueWaitTimeMetrics) {
  base::HistogramTester histogram_tester;

  SimRequest main_resource("http://example.com/index.html", "text/html");
  SimRequest image_resource("http://example.com/animated-10color.gif",
                            "image/gif");
  LoadURL("http://example.com/index.html");
  main_resource.Complete(R"(
    <body>
      <img id="data_img" width="10" height="10"
           src="data:image/gif;base64,R0lGODlhAQABAIAAAP///////yH5BAEKAAEALAAAAAABAAEAAAICTAEAOw==">
      <img id="net_img" width="10" height="10" src="animated-10color.gif">
    </body>
  )");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  std::optional<Vector<char>> data = test::ReadFromFile(
      test::BlinkWebTestsImagesTestDataPath("animated-10color.gif"));
  ASSERT_TRUE(data.has_value());
  ASSERT_FALSE(data->empty());
  // Completing the resource synchronously triggers ImageNotifyFinished() and
  // queues DispatchPendingLoadEvent with the current queue timestamp.
  image_resource.Complete(*data);

  // Advance the mock clock by 20ms without running queued main-thread tasks so
  // the pending load event experiences a deterministic 20ms queue wait time.
  task_environment().AdvanceClock(base::Milliseconds(20));
  test::RunPendingTasks();

  histogram_tester.ExpectUniqueTimeSample(
      "Blink.ImageLoader.LoadEventQueueWaitTime.DataUrl", base::Milliseconds(0),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "Blink.ImageLoader.LoadEventQueueWaitTime.Network",
      base::Milliseconds(20), 1);
  histogram_tester.ExpectTimeBucketCount(
      "Blink.ImageLoader.LoadEventQueueWaitTime", base::Milliseconds(0), 1);
  histogram_tester.ExpectTimeBucketCount(
      "Blink.ImageLoader.LoadEventQueueWaitTime", base::Milliseconds(20), 1);
  histogram_tester.ExpectTotalCount("Blink.ImageLoader.LoadEventQueueWaitTime",
                                    2);
}

TEST_F(HTMLImageElementSimMockTimeTest,
       LoadEventQueueWaitTimeMetrics_ErrorDoesNotRecord) {
  base::HistogramTester histogram_tester;

  SimRequest main_resource("http://example.com/index.html", "text/html");
  SimRequest broken_image("http://example.com/broken.gif", "image/gif");
  LoadURL("http://example.com/index.html");
  main_resource.Complete(R"(
    <body>
      <img id="broken_img" width="10" height="10" src="broken.gif">
    </body>
  )");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  // Completing an image resource with an empty body fails in
  // ImageResource::Finish() and triggers ImageNotifyFinished() on the error
  // path without queueing a load event.
  broken_image.Complete();
  task_environment().AdvanceClock(base::Milliseconds(20));
  test::RunPendingTasks();

  histogram_tester.ExpectTotalCount("Blink.ImageLoader.LoadEventQueueWaitTime",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Blink.ImageLoader.LoadEventQueueWaitTime.DataUrl", 0);
  histogram_tester.ExpectTotalCount(
      "Blink.ImageLoader.LoadEventQueueWaitTime.Network", 0);
}

class HTMLImageElementUseCounterTest : public HTMLImageElementTest {
 protected:
  bool IsCounted(WebFeature feature) {
    return GetDocument().IsUseCounted(feature);
  }
};

TEST_F(HTMLImageElementUseCounterTest, AutoSizesUseCountersNoSizes) {
  SetBodyInnerHTML(R"HTML(
    <img id="target"
         loading="lazy">
    </img>
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("target"));
  ASSERT_NE(image, nullptr);

  EXPECT_FALSE(IsCounted(WebFeature::kAutoSizesLazy));
  EXPECT_FALSE(IsCounted(WebFeature::kAutoSizesNonLazy));
}

TEST_F(HTMLImageElementUseCounterTest, AutoSizesUseCountersNonAutoSizes) {
  SetBodyInnerHTML(R"HTML(
    <img id="target"
         sizes = "33px"
         loading="lazy">
    </img>
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("target"));
  ASSERT_NE(image, nullptr);

  EXPECT_FALSE(IsCounted(WebFeature::kAutoSizesLazy));
  EXPECT_FALSE(IsCounted(WebFeature::kAutoSizesNonLazy));
}

TEST_F(HTMLImageElementUseCounterTest, AutoSizesNonLazyUseCounter) {
  SetBodyInnerHTML(R"HTML(
    <img id="target"
         sizes="auto">
    </img>
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("target"));
  ASSERT_NE(image, nullptr);

  EXPECT_FALSE(IsCounted(WebFeature::kAutoSizesLazy));
  EXPECT_TRUE(IsCounted(WebFeature::kAutoSizesNonLazy));
}

TEST_F(HTMLImageElementUseCounterTest, AutoSizesLazyUseCounter) {
  SetBodyInnerHTML(R"HTML(
    <img id="target"
         sizes="auto"
         loading="lazy">
    </img>
  )HTML");

  HTMLImageElement* image = To<HTMLImageElement>(GetElementById("target"));
  ASSERT_NE(image, nullptr);

  EXPECT_TRUE(IsCounted(WebFeature::kAutoSizesLazy));
  EXPECT_FALSE(IsCounted(WebFeature::kAutoSizesNonLazy));
}

}  // namespace blink
