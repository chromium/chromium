// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/svg/graphics/svg_image.h"

#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_op_buffer_iterator.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/core/dom/document_lifecycle.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/layout/layout_shift_tracker.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_root.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/svg/animation/smil_time_container.h"
#include "third_party/blink/renderer/core/svg/graphics/svg_image_chrome_client.h"
#include "third_party/blink/renderer/core/svg/graphics/svg_image_for_container.h"
#include "third_party/blink/renderer/core/svg/svg_image_element.h"
#include "third_party/blink/renderer/core/svg/svg_svg_element.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_canvas.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/ad_tagging_utils.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/timer.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/utils/SkNullCanvas.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

namespace {

Animation* GetAnimationForElement(LocalFrame& local_frame,
                                  const AtomicString& id) {
  Element* element = local_frame.GetDocument()->getElementById(id);
  CHECK(element);
  HeapVector<Member<Animation>> animations = element->getAnimations();
  CHECK_EQ(animations.size(), 1u);
  return animations[0].Get();
}

// Safety bound for tests that advance the SVG image timeline until a target
// animation time is reached. This is not a product behavior threshold.
constexpr int kMaxAnimationFramesToAdvance = 120;

void AdvanceSVGImageAnimationUntil(SVGImage& image,
                                   Animation& animation,
                                   AnimationTimeDelta target_time) {
  for (int i = 0; i < kMaxAnimationFramesToAdvance; ++i) {
    image.AdvanceAnimationForTesting();
    if (animation.CurrentTimeInternal().has_value() &&
        animation.CurrentTimeInternal().value() >= target_time) {
      return;
    }
  }
  FAIL() << "Timed out while advancing SVGImage animation";
}

}  // namespace

class SVGImageTest : public testing::Test, private ScopedMockOverlayScrollbars {
 public:
  SVGImage& GetImage() { return *image_; }
  void ResetImage() { image_.reset(); }

  void Load(base::span<const char> data, bool should_pause) {
    observer_ = MakeGarbageCollected<PauseControlImageObserver>(should_pause);
    image_ = SVGImage::CreateForTesting(observer_);
    image_->SetData(SharedBuffer::Create(data), true);
    test::RunPendingTasks();
  }

  void LoadUsingFileName(const String& file_name) {
    String file_path = test::BlinkWebTestsDir() + file_name;
    std::optional<Vector<char>> data = test::ReadFromFile(file_path);
    EXPECT_TRUE(data && data->size());
    scoped_refptr<SharedBuffer> image_data =
        SharedBuffer::Create(std::move(*data));

    observer_ = MakeGarbageCollected<PauseControlImageObserver>(true);
    image_ = SVGImage::CreateForTesting(observer_);
    image_->SetData(image_data, true);
    test::RunPendingTasks();
  }

  void PumpFrame() {
    Image* image = image_.get();
    std::unique_ptr<SkCanvas> null_canvas = SkMakeNullCanvas();
    SkiaPaintCanvas canvas(null_canvas.get());
    cc::PaintFlags flags;
    gfx::RectF dummy_rect(0, 0, 100, 100);
    image->Draw(&canvas, flags, dummy_rect, dummy_rect, ImageDrawOptions());
  }

 private:
  class PauseControlImageObserver
      : public GarbageCollected<PauseControlImageObserver>,
        public ImageObserver {
   public:
    PauseControlImageObserver(bool should_pause)
        : should_pause_(should_pause) {}

    void DecodedSizeChangedTo(const Image*, size_t new_size) override {}

    bool ShouldPauseAnimation(const Image*) override { return should_pause_; }

    void Changed(const Image*) override {}

    void AsyncLoadCompleted(const blink::Image*) override {}

    void Trace(Visitor* visitor) const override {
      ImageObserver::Trace(visitor);
    }

   private:
    bool should_pause_;
  };
  test::TaskEnvironment task_environment_;
  Persistent<PauseControlImageObserver> observer_;
  scoped_refptr<SVGImage> image_;
};

const char kAnimatedDocument[] =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'>"
    "<style>"
    "@keyframes rot {"
    " from { transform: rotate(0deg); } to { transform: rotate(-360deg); }"
    "}"
    ".spinner {"
    " transform-origin: 50%% 50%%;"
    " animation-name: rot;"
    " animation-duration: 4s;"
    " animation-iteration-count: infinite;"
    " animation-timing-function: linear;"
    "}"
    "</style>"
    "<path class='spinner' fill='none' d='M 8,1.125 A 6.875,6.875 0 1 1 "
    "1.125,8' stroke-width='2' stroke='blue'/>"
    "</svg>";

const char kFiniteCssAnimatedDocument[] = R"SVG(
<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 10'>
  <style>
    @keyframes slide {
      from { transform: translateX(0px); }
      to { transform: translateX(90px); }
    }
    #box {
      transform-box: fill-box;
      animation: slide 1s linear 1 normal forwards;
    }
  </style>
  <rect id='box' width='10' height='10' fill='blue'/>
</svg>
)SVG";

const char kPausedFiniteCssAnimatedDocument[] = R"SVG(
<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 10'>
  <style>
    @keyframes slide {
      from { transform: translateX(0px); }
      to { transform: translateX(90px); }
    }
    #box {
      transform-box: fill-box;
      animation: slide 1s linear -0.5s 1 normal forwards paused;
    }
  </style>
  <rect id='box' width='10' height='10' fill='blue'/>
</svg>
)SVG";

TEST_F(SVGImageTest, TimelineSuspendAndResume) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(kAnimatedDocument), kShouldPause);
  SVGImageChromeClient& chrome_client = GetImage().ChromeClientForTesting();
  DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>* timer =
      MakeGarbageCollected<
          DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>>(
          scheduler::GetSingleThreadTaskRunnerForTesting(), &chrome_client,
          &SVGImageChromeClient::AnimationTimerFired);
  chrome_client.SetTimerForTesting(timer);

  // Simulate a draw. Cause a frame (timer) to be scheduled.
  PumpFrame();
  EXPECT_TRUE(GetImage().MaybeAnimated());
  EXPECT_TRUE(timer->Value().IsActive());

  // Fire the timer/trigger a frame update. Since the observer always returns
  // true for shouldPauseAnimation, this will result in the timeline being
  // suspended.
  test::RunDelayedTasks(base::Milliseconds(1) +
                        timer->Value().NextFireInterval());
  EXPECT_TRUE(chrome_client.IsSuspended());
  EXPECT_FALSE(timer->Value().IsActive());

  // Simulate a draw. This should resume the animation again.
  PumpFrame();
  EXPECT_TRUE(timer->Value().IsActive());
  EXPECT_FALSE(chrome_client.IsSuspended());
}

TEST_F(SVGImageTest, ResetAnimation) {
  const bool kShouldPause = false;
  Load(base::span_from_cstring(kAnimatedDocument), kShouldPause);
  SVGImageChromeClient& chrome_client = GetImage().ChromeClientForTesting();
  DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>* timer =
      MakeGarbageCollected<
          DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>>(
          scheduler::GetSingleThreadTaskRunnerForTesting(), &chrome_client,
          &SVGImageChromeClient::AnimationTimerFired);
  chrome_client.SetTimerForTesting(timer);

  // Simulate a draw. Cause a frame (timer) to be scheduled.
  PumpFrame();
  EXPECT_TRUE(GetImage().MaybeAnimated());
  EXPECT_TRUE(timer->Value().IsActive());

  // Reset the animation. This will suspend the timeline but not cancel the
  // timer.
  GetImage().ResetAnimation();
  EXPECT_TRUE(chrome_client.IsSuspended());
  EXPECT_TRUE(timer->Value().IsActive());

  // Fire the timer/trigger a frame update. The timeline will remain
  // suspended and no frame will be scheduled.
  test::RunDelayedTasks(base::Milliseconds(1) +
                        timer->Value().NextFireInterval());
  EXPECT_TRUE(chrome_client.IsSuspended());
  EXPECT_FALSE(timer->Value().IsActive());

  // Simulate a draw. This should resume the animation again.
  PumpFrame();
  EXPECT_FALSE(chrome_client.IsSuspended());
  EXPECT_TRUE(timer->Value().IsActive());
}

// Verifies that a finished finite CSS animation is still treated as animated
// so reload/reset paths can restart it from the beginning.
TEST_F(SVGImageTest, FinishedFiniteCssAnimationStillMaybeAnimated) {
  const bool kShouldPause = false;
  Load(base::span_from_cstring(kFiniteCssAnimatedDocument), kShouldPause);
  PumpFrame();

  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  Animation* animation =
      GetAnimationForElement(*local_frame, AtomicString("box"));
  ASSERT_TRUE(animation);
  AdvanceSVGImageAnimationUntil(GetImage(), *animation,
                                ANIMATION_TIME_DELTA_FROM_SECONDS(1));
  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_GE(animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(1));

  EXPECT_TRUE(GetImage().MaybeAnimated());
}

// Verifies that ResetAnimation() rewinds a finished finite CSS animation back
// to the first frame even after it has remained idle, and leaves playback in a
// runnable state.
TEST_F(SVGImageTest,
       ResetAnimationRestoresPlaybackForFinishedFiniteCssAnimation) {
  const bool kShouldPause = false;
  Load(base::span_from_cstring(kFiniteCssAnimatedDocument), kShouldPause);

  SVGImageChromeClient& chrome_client = GetImage().ChromeClientForTesting();
  DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>* timer =
      MakeGarbageCollected<
          DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>>(
          scheduler::GetSingleThreadTaskRunnerForTesting(), &chrome_client,
          &SVGImageChromeClient::AnimationTimerFired);
  chrome_client.SetTimerForTesting(timer);

  PumpFrame();

  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  Animation* animation =
      GetAnimationForElement(*local_frame, AtomicString("box"));
  ASSERT_TRUE(animation);
  AdvanceSVGImageAnimationUntil(GetImage(), *animation,
                                ANIMATION_TIME_DELTA_FROM_SECONDS(1));
  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_GE(animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(1));

  test::RunDelayedTasks(base::Milliseconds(1) +
                        timer->Value().NextFireInterval());
  PumpFrame();

  GetImage().ResetAnimation();
  PumpFrame();

  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_LT(animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(1));

  EXPECT_FALSE(chrome_client.IsSuspended());
  EXPECT_TRUE(timer->Value().IsActive());
  EXPECT_NE(animation->playState(), V8AnimationPlayState::Enum::kPaused);
  EXPECT_NE(animation->playState(), V8AnimationPlayState::Enum::kFinished);
}

// Verifies that ResetAnimation() rewinds a running finite CSS animation in an
// isolated SVG image and keeps it runnable after the reset frame.
TEST_F(SVGImageTest, ResetAnimationRewindsRunningFiniteCssAnimation) {
  const bool kShouldPause = false;
  Load(base::span_from_cstring(kFiniteCssAnimatedDocument), kShouldPause);

  SVGImageChromeClient& chrome_client = GetImage().ChromeClientForTesting();
  DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>* timer =
      MakeGarbageCollected<
          DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>>(
          scheduler::GetSingleThreadTaskRunnerForTesting(), &chrome_client,
          &SVGImageChromeClient::AnimationTimerFired);
  chrome_client.SetTimerForTesting(timer);

  PumpFrame();

  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  Animation* animation =
      GetAnimationForElement(*local_frame, AtomicString("box"));
  ASSERT_TRUE(animation);
  AdvanceSVGImageAnimationUntil(GetImage(), *animation,
                                ANIMATION_TIME_DELTA_FROM_SECONDS(0.5));
  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_GE(animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(0.5));

  GetImage().ResetAnimation();
  PumpFrame();

  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_LT(animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(0.5));
  EXPECT_FALSE(chrome_client.IsSuspended());
  EXPECT_TRUE(timer->Value().IsActive());
  EXPECT_NE(animation->playState(), V8AnimationPlayState::Enum::kPaused);
  EXPECT_NE(animation->playState(), V8AnimationPlayState::Enum::kFinished);
}

// Verifies that ResetAnimation() does not resume a CSS-paused finite animation.
TEST_F(SVGImageTest, ResetAnimationPreservesPausedFiniteCssAnimation) {
  const bool kShouldPause = false;
  Load(base::span_from_cstring(kPausedFiniteCssAnimatedDocument), kShouldPause);

  SVGImageChromeClient& chrome_client = GetImage().ChromeClientForTesting();
  DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>* timer =
      MakeGarbageCollected<
          DisallowNewWrapper<HeapTaskRunnerTimer<SVGImageChromeClient>>>(
          scheduler::GetSingleThreadTaskRunnerForTesting(), &chrome_client,
          &SVGImageChromeClient::AnimationTimerFired);
  chrome_client.SetTimerForTesting(timer);

  PumpFrame();

  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  Animation* animation =
      GetAnimationForElement(*local_frame, AtomicString("box"));
  ASSERT_TRUE(animation);
  EXPECT_EQ(animation->playState(), V8AnimationPlayState::Enum::kPaused);
  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_EQ(animation->CurrentTimeInternal().value(), AnimationTimeDelta());

  GetImage().ResetAnimation();
  PumpFrame();

  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_EQ(animation->CurrentTimeInternal().value(), AnimationTimeDelta());
  EXPECT_EQ(animation->playState(), V8AnimationPlayState::Enum::kPaused);

  AnimationTimeDelta rewind_time = animation->CurrentTimeInternal().value();

  EXPECT_TRUE(timer->Value().IsActive());
  test::RunDelayedTasks(base::Milliseconds(1) +
                        timer->Value().NextFireInterval());
  PumpFrame();

  ASSERT_TRUE(animation->CurrentTimeInternal().has_value());
  EXPECT_EQ(animation->CurrentTimeInternal().value(), rewind_time);
  EXPECT_EQ(animation->playState(), V8AnimationPlayState::Enum::kPaused);
}

TEST_F(SVGImageTest, SupportsSubsequenceCaching) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(kAnimatedDocument), kShouldPause);
  PumpFrame();
  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  EXPECT_TRUE(local_frame->GetDocument()->IsSVGDocument());
  LayoutObject* svg_root = local_frame->View()->GetLayoutView()->FirstChild();
  EXPECT_TRUE(svg_root->IsSVGRoot());
  EXPECT_TRUE(To<LayoutBoxModelObject>(svg_root)
                  ->Layer()
                  ->SupportsSubsequenceCaching());
}

TEST_F(SVGImageTest, LayoutShiftTrackerDisabled) {
  const bool kDontPause = false;
  Load(
      base::span_from_cstring("<svg xmlns='http://www.w3.org/2000/svg'></svg>"),
      kDontPause);
  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  EXPECT_TRUE(local_frame->GetDocument()->IsSVGDocument());
  auto& layout_shift_tracker = local_frame->View()->GetLayoutShiftTracker();
  EXPECT_FALSE(layout_shift_tracker.IsActive());
}

TEST_F(SVGImageTest, SetSizeOnVisualViewport) {
  const bool kDontPause = false;
  Load(base::span_from_cstring(
           "<svg xmlns='http://www.w3.org/2000/svg' width='200' height='100'>"
           "   <rect id='green' width='100%' height='100%' fill='green' />"
           "</svg>"),
       kDontPause);
  PumpFrame();
  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  ASSERT_FALSE(local_frame->View()->Size().IsEmpty());
  EXPECT_EQ(local_frame->View()->Size(),
            GetImage().GetPageForTesting()->GetVisualViewport().Size());
}

TEST_F(SVGImageTest, IsSizeAvailable) {
  const bool kShouldPause = false;
  Load(
      base::span_from_cstring("<svg xmlns='http://www.w3.org/2000/svg'></svg>"),
      kShouldPause);
  EXPECT_TRUE(GetImage().IsSizeAvailable());

  Load(base::span_from_cstring("<notsvg></notsvg>"), kShouldPause);
  EXPECT_FALSE(GetImage().IsSizeAvailable());

  Load(base::span_from_cstring(
           "<notsvg xmlns='http://www.w3.org/2000/svg'></notsvg>"),
       kShouldPause);
  EXPECT_FALSE(GetImage().IsSizeAvailable());
}

TEST_F(SVGImageTest, DisablesSMILEvents) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(kAnimatedDocument), kShouldPause);
  LocalFrame* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  EXPECT_TRUE(local_frame->GetDocument()->IsSVGDocument());
  SMILTimeContainer* time_container =
      To<SVGSVGElement>(local_frame->GetDocument()->documentElement())
          ->TimeContainer();
  EXPECT_TRUE(time_container->EventsDisabled());
}

TEST_F(SVGImageTest, PaintFrameForCurrentFrameWithMQAndZoom) {
  const bool kShouldPause = false;
  Load(base::span_from_cstring(R"SVG(
         <svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>
           <style>@media(max-width:50px){rect{fill:blue}}</style>
           <rect width='10' height='10' fill='red'/>
         </svg>)SVG"),
       kShouldPause);

  auto container =
      SVGImageForContainer::Create(GetImage(), gfx::SizeF(100, 100), 2, nullptr,
                                   mojom::blink::PreferredColorScheme::kLight);
  SkBitmap bitmap =
      container->AsSkBitmapForCurrentFrame(kDoNotRespectImageOrientation);
  ASSERT_EQ(bitmap.width(), 100);
  ASSERT_EQ(bitmap.height(), 100);
  EXPECT_EQ(bitmap.getColor(10, 10), SK_ColorBLUE);
  EXPECT_EQ(bitmap.getColor(90, 10), SK_ColorBLUE);
  EXPECT_EQ(bitmap.getColor(10, 90), SK_ColorBLUE);
  EXPECT_EQ(bitmap.getColor(90, 90), SK_ColorBLUE);
}

TEST_F(SVGImageTest, SVGWithSmilAnimationIsAnimated) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(R"SVG(
         <svg xmlns="http://www.w3.org/2000/svg">
           <rect width="10" height="10"/>
           <animateTransform attributeName="transform" type="rotate"
                             from="0 5 5" to="360 5 5" dur="1s"
                             repeatCount="indefinite"/>
         </svg>)SVG"),
       kShouldPause);

  EXPECT_TRUE(GetImage().MaybeAnimated());
}

TEST_F(SVGImageTest, NestedSVGWithSmilAnimationIsAnimated) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(R"SVG(
         <svg xmlns="http://www.w3.org/2000/svg">
           <svg>
             <rect width="10" height="10"/>
             <animateTransform attributeName="transform" type="rotate"
                               from="0 5 5" to="360 5 5" dur="1s"
                               repeatCount="indefinite"/>
           </svg>
         </svg>)SVG"),
       kShouldPause);

  EXPECT_TRUE(GetImage().MaybeAnimated());
}

TEST_F(SVGImageTest, ContainerScaleChangeNoLayoutWithoutNSS) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(R"SVG(
         <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
           <g>
             <rect width="10" height="10"/>
           </g>
         </svg>)SVG"),
       kShouldPause);
  auto* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  auto* svg_root = DynamicTo<LayoutSVGRoot>(
      local_frame->View()->GetLayoutView()->FirstChild());
  ASSERT_TRUE(svg_root);
  ASSERT_EQ(svg_root->GetContainerScale(), gfx::Vector2dF(1, 1));
  svg_root->SetContainerScale(gfx::Vector2dF(2, 2));
  // Since the document does not have an non-scaling-stroke content, layout
  // should not be triggered.
  ASSERT_FALSE(svg_root->NeedsLayout());
}

TEST_F(SVGImageTest, ContainerScaleChangeLayoutWithNSS) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(R"SVG(
         <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
           <g>
             <rect width="10" height="10" stroke="blue"
                   vector-effect="non-scaling-stroke"/>
           </g>
         </svg>)SVG"),
       kShouldPause);
  auto* local_frame =
      To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
  auto* svg_root = DynamicTo<LayoutSVGRoot>(
      local_frame->View()->GetLayoutView()->FirstChild());
  ASSERT_TRUE(svg_root);
  ASSERT_EQ(svg_root->GetContainerScale(), gfx::Vector2dF(1, 1));
  svg_root->SetContainerScale(gfx::Vector2dF(2, 2));
  // Since the document has non-scaling-stroke content, layout should be
  // triggered.
  ASSERT_TRUE(svg_root->NeedsLayout());
}

class SVGImageSimTest : public SimTest, private ScopedMockOverlayScrollbars {
 public:
  static void WaitForTimer(TimerBase& timer) {
    if (!timer.IsActive()) {
      return;
    }
    test::RunDelayedTasks(base::Milliseconds(1) + timer.NextFireInterval());
  }
};

TEST_F(SVGImageSimTest, PageVisibilityHiddenToVisible) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimSubresourceRequest image_resource("https://example.com/image.svg",
                                       "image/svg+xml");
  LoadURL("https://example.com/");
  main_resource.Complete("<img src='image.svg' width='100' id='image'>");
  image_resource.Complete(kAnimatedDocument);

  Compositor().BeginFrame();
  test::RunPendingTasks();

  Element* element = GetElementById("image");
  ASSERT_TRUE(IsA<HTMLImageElement>(element));

  ImageResourceContent* image_content =
      To<HTMLImageElement>(*element).CachedImage();
  ASSERT_TRUE(image_content);
  ASSERT_TRUE(image_content->IsLoaded());
  ASSERT_TRUE(image_content->HasImage());
  Image* image = image_content->GetImage();
  ASSERT_TRUE(IsA<SVGImage>(image));
  SVGImageChromeClient& svg_image_chrome_client =
      To<SVGImage>(*image).ChromeClientForTesting();
  TimerBase& timer = svg_image_chrome_client.GetTimerForTesting();

  // Wait for the next animation frame to be triggered, and then trigger a new
  // frame. The image animation timeline should be running.
  WaitForTimer(timer);
  Compositor().BeginFrame();

  EXPECT_FALSE(svg_image_chrome_client.IsSuspended());

  // Set page visibility to 'hidden', and then wait for the animation timer to
  // fire. This should suspend the image animation. (Suspend the image's
  // animation timeline.)
  WebView().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*initial_state=*/false);
  test::RunDelayedTasks(base::Milliseconds(1) + timer.NextFireInterval());

  EXPECT_TRUE(svg_image_chrome_client.IsSuspended());

  // Set page visibility to 'visible' - this should schedule a new animation
  // frame and resume the image animation.
  WebView().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*initial_state=*/false);
  test::RunDelayedTasks(base::Milliseconds(1) + timer.NextFireInterval());
  Compositor().BeginFrame();

  EXPECT_FALSE(svg_image_chrome_client.IsSuspended());
}

const char kSmilAnimatedDocument[] = R"SVG(
<svg xmlns='http://www.w3.org/2000/svg' fill='red' width='10' height='10'>
  <circle cx='5' cy='5'>
    <animate attributeName='r' values='0; 10; 0' dur='10s'
             repeatCount='indefinite'/>
  </circle>
</svg>
)SVG";

TEST_F(SVGImageSimTest, AnimationsPausedWhenImageScrolledOutOfView) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimSubresourceRequest image_resource("https://example.com/image.svg",
                                       "image/svg+xml");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <img src="image.svg" width="20" id="image">
    <div style="height: 10000px"></div>
  )HTML");
  image_resource.Complete(kSmilAnimatedDocument);

  Compositor().BeginFrame();
  test::RunPendingTasks();

  Element* element = GetElementById("image");
  ASSERT_TRUE(IsA<HTMLImageElement>(element));

  ImageResourceContent* image_content =
      To<HTMLImageElement>(*element).CachedImage();
  ASSERT_TRUE(image_content);
  ASSERT_TRUE(image_content->IsLoaded());
  ASSERT_TRUE(image_content->HasImage());
  Image* image = image_content->GetImage();
  ASSERT_TRUE(IsA<SVGImage>(image));
  SVGImage& svg_image = To<SVGImage>(*image);
  ASSERT_TRUE(svg_image.MaybeAnimated());
  auto& svg_image_chrome_client = svg_image.ChromeClientForTesting();
  TimerBase& timer = svg_image_chrome_client.GetTimerForTesting();

  // Wait for the next animation frame to be triggered, and then trigger a new
  // frame. The image animation timeline should be running.
  WaitForTimer(timer);
  Compositor().BeginFrame();

  EXPECT_FALSE(svg_image_chrome_client.IsSuspended());
  EXPECT_TRUE(timer.IsActive());

  // Scroll down to the bottom of the document to move the image out of the
  // viewport, and then wait for the animation timer to fire. This triggers an
  // "image changed" notification, which (re)sets the delay-invalidation
  // flag. The following begin-frame then observes that the image is not
  // visible.
  GetDocument().domWindow()->scrollByForTesting(0, 10000);
  test::RunDelayedTasks(base::Milliseconds(1) + timer.NextFireInterval());
  Compositor().BeginFrame();
  EXPECT_TRUE(timer.IsActive());

  // Trigger another animation frame. This makes the WillRenderImage() query
  // return false (because delay-invalidation is set), which in turn suspends
  // the image animation. (Suspend the image's animation timeline.)
  test::RunDelayedTasks(base::Milliseconds(1) + timer.NextFireInterval());

  EXPECT_TRUE(svg_image_chrome_client.IsSuspended());
  EXPECT_FALSE(timer.IsActive());

  // Scroll back up to make the image visible. The following paint observes
  // that the image is now visible, and triggers a paint that resume the image
  // animation.
  GetDocument().domWindow()->scrollByForTesting(0, -10000);
  Compositor().BeginFrame();

  EXPECT_FALSE(svg_image_chrome_client.IsSuspended());
  EXPECT_TRUE(timer.IsActive());
}

TEST_F(SVGImageSimTest, AnimationsResumedWhenImageScrolledIntoView) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimSubresourceRequest image_resource("https://example.com/image.svg",
                                       "image/svg+xml");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      .change {
        will-change: transform;
      }
    </style>
    <div style="height: 100vh"></div>
    <div class="change">
      <img src="image.svg" width="20" id="image">
    </div>
  )HTML");
  image_resource.Complete(kAnimatedDocument);

  Compositor().BeginFrame();

  Element* element = GetElementById("image");
  ASSERT_TRUE(IsA<HTMLImageElement>(element));

  ImageResourceContent* image_content =
      To<HTMLImageElement>(*element).CachedImage();
  ASSERT_TRUE(image_content);
  ASSERT_TRUE(image_content->IsLoaded());
  ASSERT_TRUE(image_content->HasImage());
  Image* image = image_content->GetImage();
  ASSERT_TRUE(IsA<SVGImage>(image));
  SVGImage& svg_image = To<SVGImage>(*image);
  ASSERT_TRUE(svg_image.MaybeAnimated());
  auto& svg_image_chrome_client = svg_image.ChromeClientForTesting();
  TimerBase& timer = svg_image_chrome_client.GetTimerForTesting();

  // The image animation is running after being started by the paint above.
  EXPECT_FALSE(svg_image_chrome_client.IsSuspended());
  EXPECT_TRUE(timer.IsActive());

  // Process pending timers. This will suspend the image animation.
  WaitForTimer(timer);
  WaitForTimer(timer);

  EXPECT_TRUE(svg_image_chrome_client.IsSuspended());
  EXPECT_FALSE(timer.IsActive());

  // Mutate the image's container triggering a paint that restarts the image
  // animation.
  Element* div = element->parentElement();
  div->removeAttribute(html_names::kClassAttr);

  Compositor().BeginFrame();

  // Wait for the next animation frame.
  WaitForTimer(timer);

  // Scroll down to make the image appear in the viewport, and then wait for
  // the animation timer to fire.
  GetDocument().domWindow()->scrollByForTesting(0, 10000);
  Compositor().BeginFrame();

  EXPECT_FALSE(svg_image_chrome_client.IsSuspended());
  EXPECT_TRUE(timer.IsActive());
}

TEST_F(SVGImageSimTest, TwoImagesSameSVGImageDifferentSize) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimSubresourceRequest image_resource("https://example.com/image.svg",
                                       "image/svg+xml");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <img src="image.svg" style="width: 100px">
    <img src="image.svg" style="width: 200px">
  )HTML");
  image_resource.Complete(R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
       <rect fill="green" width="100" height="100"/>
    </svg>
  )SVG");

  Compositor().BeginFrame();
  test::RunPendingTasks();
  // The previous frame should result in a stable state and should not schedule
  // new visual updates.
  EXPECT_FALSE(Compositor().NeedsBeginFrame());
}

// Verifies that a cached SVGImage reused by a detached <img> paints from the
// initial frame once the new element attaches layout, even after a finite CSS
// animation has finished and remained idle.
TEST_F(SVGImageSimTest, CachedFiniteCssAnimationResetWhileDetached) {
  SimRequest main_resource("https://example.com/page.html", "text/html");
  SimSubresourceRequest image_resource("https://example.com/image.svg",
                                       "image/svg+xml");
  LoadURL("https://example.com/page.html");
  main_resource.Complete(
      "<img src='image.svg' width='100' id='visible'>"
      "<img width='100' id='hidden' style='display: none'>");
  image_resource.Complete(kFiniteCssAnimatedDocument);

  Compositor().BeginFrame();
  test::RunPendingTasks();

  Element* visible_element = GetElementById("visible");
  ASSERT_TRUE(IsA<HTMLImageElement>(visible_element));
  ImageResourceContent* visible_image_content =
      To<HTMLImageElement>(*visible_element).CachedImage();
  ASSERT_TRUE(visible_image_content);
  ASSERT_TRUE(visible_image_content->IsLoaded());
  ASSERT_TRUE(visible_image_content->HasImage());
  Image* first_image = visible_image_content->GetImage();
  ASSERT_TRUE(IsA<SVGImage>(first_image));

  LocalFrame* first_local_frame = To<LocalFrame>(
      To<SVGImage>(*first_image).GetPageForTesting()->MainFrame());
  Animation* first_animation =
      GetAnimationForElement(*first_local_frame, AtomicString("box"));
  ASSERT_TRUE(first_animation);
  SVGImage& svg_image = To<SVGImage>(*first_image);
  AdvanceSVGImageAnimationUntil(svg_image, *first_animation,
                                ANIMATION_TIME_DELTA_FROM_SECONDS(1));
  ASSERT_TRUE(first_animation->CurrentTimeInternal().has_value());
  EXPECT_GE(first_animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(1));

  Compositor().BeginFrame();
  test::RunPendingTasks();

  Element* hidden_element = GetElementById("hidden");
  ASSERT_TRUE(IsA<HTMLImageElement>(hidden_element));
  EXPECT_FALSE(hidden_element->GetLayoutObject());
  hidden_element->setAttribute(html_names::kSrcAttr, AtomicString("image.svg"));
  test::RunPendingTasks();

  ImageResourceContent* hidden_image_content =
      To<HTMLImageElement>(*hidden_element).CachedImage();
  ASSERT_TRUE(hidden_image_content);
  ASSERT_TRUE(hidden_image_content->IsLoaded());
  ASSERT_TRUE(hidden_image_content->HasImage());
  Image* second_image = hidden_image_content->GetImage();
  ASSERT_TRUE(IsA<SVGImage>(second_image));
  EXPECT_EQ(second_image, first_image);

  LocalFrame* second_local_frame = To<LocalFrame>(
      To<SVGImage>(*second_image).GetPageForTesting()->MainFrame());
  Animation* hidden_animation =
      GetAnimationForElement(*second_local_frame, AtomicString("box"));
  ASSERT_TRUE(hidden_animation);
  ASSERT_TRUE(hidden_animation->CurrentTimeInternal().has_value());
  EXPECT_GE(hidden_animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(1));

  visible_element->setAttribute(html_names::kStyleAttr,
                                AtomicString("display: none"));
  hidden_element->removeAttribute(html_names::kStyleAttr);
  Compositor().BeginFrame();
  test::RunPendingTasks();

  EXPECT_TRUE(hidden_element->GetLayoutObject());

  Animation* visible_animation =
      GetAnimationForElement(*second_local_frame, AtomicString("box"));
  ASSERT_TRUE(visible_animation);
  ASSERT_TRUE(visible_animation->CurrentTimeInternal().has_value());
  EXPECT_LT(visible_animation->CurrentTimeInternal().value(),
            ANIMATION_TIME_DELTA_FROM_SECONDS(0.1));
}

TEST_F(SVGImageSimTest, SVGWithXSLT) {
  // To make "https" scheme counted as "Blink.UseCounter.Extensions.Features",
  // we should make it recognized as an extension.
  CommonSchemeRegistry::RegisterURLSchemeAsExtension("https");

  SimRequest main_resource("https://example.com/", "text/html");
  SimSubresourceRequest image_resource("https://example.com/image.svg",
                                       "image/svg+xml");

  base::HistogramTester histograms;
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <img src="image.svg">
  )HTML");
  image_resource.Complete(R"SVG(<?xml version="1.0"?>
<?xml-stylesheet type="text/xsl" href="#stylesheet"?>
<!DOCTYPE svg [
<!ATTLIST xsl:stylesheet
id ID #REQUIRED>
]>
<svg>
    <xsl:stylesheet id="stylesheet" xmlns:xsl="http://www.w3.org/1999/XSL/Transform" xmlns:svg="http://www.w3.org/2000/svg"></xsl:stylesheet>
</svg>)SVG");

  Compositor().BeginFrame();
  test::RunPendingTasks();
  // The previous frame should result in a stable state and should not schedule
  // new visual updates.
  EXPECT_FALSE(Compositor().NeedsBeginFrame());

  // Ensure |UseCounter.DidCommitLoad| is called once.
  // Since we cannot use |UseCounter.IsCounted(WebFeature::kPageVisits)|, we
  // check the histogram updated in |DidCommitLoad|.
  histograms.ExpectBucketCount("Blink.UseCounter.Extensions.Features",
                               WebFeature::kPageVisits, 1);
}

namespace {

size_t CountPaintOpType(const cc::PaintRecord& record, cc::PaintOpType type) {
  size_t count = 0;
  for (const cc::PaintOp& op : record) {
    if (op.IsPaintOpWithFlags()) {
      const cc::PaintFlags& flags =
          static_cast<const cc::PaintOpWithFlags&>(op).flags;
      if (const cc::PaintShader* shader = flags.getShader()) {
        if (shader->shader_type() == cc::PaintShader::Type::kPaintRecord) {
          count += CountPaintOpType(*shader->paint_record(), type);
        }
      }
    }
    if (op.GetType() == type) {
      ++count;
    } else if (op.GetType() == cc::PaintOpType::kDrawRecord) {
      const auto& record_op = static_cast<const cc::DrawRecordOp&>(op);
      count += CountPaintOpType(record_op.record, type);
    }
  }
  return count;
}

}  // namespace

// Tests the culling of invisible sprites from a larger sprite sheet.
TEST_F(SVGImageSimTest, SpriteSheetCulling) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(
      "<style>"
      "  body { zoom: 2.5; }"
      "  #div {"
      "    width: 100px;"
      "    height: 100px;"
      "    background-image: url(\"data:image/svg+xml,"
      "      <svg xmlns='http://www.w3.org/2000/svg' width='100' height='300'>"
      "        <circle cx='50' cy='50' r='10' fill='red'/>"
      "        <circle cx='50' cy='150' r='10' fill='green'/>"
      "        <circle cx='25' cy='250' r='10' fill='blue'/>"
      "        <circle cx='50' cy='250' r='10' fill='blue'/>"
      "        <circle cx='75' cy='250' r='10' fill='blue'/>"
      "      </svg>\");"
      "    background-position-y: -100px;"
      "    background-repeat: no-repeat;"
      "  }"
      "</style>"
      "<div id='div'></div>");

  Compositor().BeginFrame();

  // Initially, only the green circle should be recorded.
  PaintRecord record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the height so one green circle and three blue circles are visible,
  // and ensure four circles are recorded.
  Element* div = GetElementById("div");
  div->setAttribute(html_names::kStyleAttr, AtomicString("height: 200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(4U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the background position so only the three blue circles are visible,
  // and ensure three circles are recorded.
  div->setAttribute(
      html_names::kStyleAttr,
      AtomicString("height: 200px; background-position-y: -200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(3U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));
}

// Tests the culling of invisible sprites from a larger sprite sheet where the
// element also has a border-radius. This is intended to cover the
// Image::ApplyShader() fast-path in GraphicsContext::DrawImageRRect().
TEST_F(SVGImageSimTest, SpriteSheetCullingBorderRadius) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(
      "<style>"
      "  body { zoom: 2.5; }"
      "  #div {"
      "    width: 100px;"
      "    height: 100px;"
      "    background-image: url(\"data:image/svg+xml,"
      "      <svg xmlns='http://www.w3.org/2000/svg' width='100' height='300'>"
      "        <circle cx='50' cy='50' r='10' fill='red'/>"
      "        <circle cx='50' cy='150' r='10' fill='green'/>"
      "        <circle cx='25' cy='250' r='10' fill='blue'/>"
      "        <circle cx='50' cy='250' r='10' fill='blue'/>"
      "        <circle cx='75' cy='250' r='10' fill='blue'/>"
      "      </svg>\");"
      "    background-position-y: -100px;"
      "    background-repeat: no-repeat;"
      "    border-radius: 5px;"
      "  }"
      "</style>"
      "<div id='div'></div>");

  Compositor().BeginFrame();

  // Initially, only the green circle should be recorded.
  PaintRecord record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawRRect));
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the height so one green circle and three blue circles are visible,
  // and ensure four circles are recorded.
  Element* div = GetElementById("div");
  div->setAttribute(html_names::kStyleAttr, AtomicString("height: 200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawRRect));
  EXPECT_EQ(4U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));
}

// Similar to `SpriteSheetCulling` but using a full-sized sprite sheet <img>
// element with absolute positioning under overflow: hidden. This pattern is
// used by Google Docs.
TEST_F(SVGImageSimTest, ClippedAbsoluteImageSpriteSheetCulling) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
        body { zoom: 2.5; }
        #div {
          width: 100px;
          height: 100px;
          overflow: hidden;
          position: relative;
        }
        #image {
          position: absolute;
          left: 0;
          top: -100px;
        }
      </style>
      <div id="div">
        <img id="image" src="data:image/svg+xml,
            <svg xmlns='http://www.w3.org/2000/svg' width='100' height='400'>
              <circle cx='50' cy='50' r='10' fill='red'/>
              <circle cx='50' cy='150' r='10' fill='green'/>
              <circle cx='25' cy='250' r='10' fill='blue'/>
              <circle cx='50' cy='250' r='10' fill='blue'/>
              <circle cx='75' cy='250' r='10' fill='blue'/>
            </svg>">
      </div>
  )HTML");

  Compositor().BeginFrame();

  // Initially, only the green circle should be recorded.
  PaintRecord record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the div's height so one green circle and three blue circles are
  // visible, and ensure four circles are recorded.
  Element* div_element = GetElementById("div");
  div_element->setAttribute(html_names::kStyleAttr,
                            AtomicString("height: 200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(4U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the image's position so only the three blue circles are visible,
  // and ensure three circles are recorded.
  Element* image_element = GetElementById("image");
  image_element->setAttribute(html_names::kStyleAttr,
                              AtomicString("top: -200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(3U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));
}

// Similar to `SpriteSheetCulling` but using a full-sized sprite sheet <img>
// element under overflow: hidden. This differs from
// `ClippedAbsoluteImageSpriteSheetCulling` because static positioning and
// margin are used to position the image, rather than absolute positioning.
TEST_F(SVGImageSimTest, ClippedStaticImageSpriteSheetCulling) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
        body { zoom: 2.5; }
        #div {
          width: 100px;
          height: 100px;
          overflow: hidden;
          position: relative;
        }
        #image {
          margin-top: -100px;
        }
      </style>
      <div id="div">
        <img id="image" src="data:image/svg+xml,
            <svg xmlns='http://www.w3.org/2000/svg' width='100' height='400'>
              <circle cx='50' cy='50' r='10' fill='red'/>
              <circle cx='50' cy='150' r='10' fill='green'/>
              <circle cx='25' cy='250' r='10' fill='blue'/>
              <circle cx='50' cy='250' r='10' fill='blue'/>
              <circle cx='75' cy='250' r='10' fill='blue'/>
            </svg>">
      </div>
  )HTML");

  Compositor().BeginFrame();

  // Initially, only the green circle should be recorded.
  PaintRecord record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the div's height so one green circle and three blue circles are
  // visible, and ensure four circles are recorded.
  Element* div_element = GetElementById("div");
  div_element->setAttribute(html_names::kStyleAttr,
                            AtomicString("height: 200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(4U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the image's position so only the three blue circles are visible,
  // and ensure three circles are recorded.
  Element* image_element = GetElementById("image");
  image_element->setAttribute(html_names::kStyleAttr,
                              AtomicString("margin-top: -200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(3U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the div's position to be fractional and ensure only three blue
  // circles are still recorded.
  div_element->setAttribute(html_names::kStyleAttr,
                            AtomicString("margin-left: 0.5px; height: 200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(3U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));
}

// Similar to `SpriteSheetCulling` but using a regular scrolling interest rect
// that isn't clipping to a specific sprite within the image. To avoid
// regressing non-sprite-sheet paint performance with additional invalidatoins,
// we want to avoid special culling in these cases.
TEST_F(SVGImageSimTest, InterestRectDoesNotCullImageSpriteSheet) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
        body { zoom: 2.5; }
        #div {
          width: 200px;
          height: 10000px;
          overflow: hidden;
          position: relative;
        }
        #image {
          position: absolute;
          left: 0;
          top: 0;
        }
      </style>
      <div id="div">
        <img id="image" src="data:image/svg+xml,
            <svg xmlns='http://www.w3.org/2000/svg' width='100' height='6000'>
              <circle cx='50' cy='50' r='10' fill='green'/>
              <circle cx='25' cy='5950' r='10' fill='blue'/>
              <circle cx='50' cy='5950' r='10' fill='blue'/>
              <circle cx='75' cy='5950' r='10' fill='blue'/>
            </svg>">
      </div>
  )HTML");

  Compositor().BeginFrame();

  // The sprite sheet optimization in `ImagePainter::PaintReplaced` should not
  // apply because the scrolling interest rect is not for a specific sprite
  // within the image, and all circles should be recorded.
  PaintRecord record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(4U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the div's width and height so that it creates a cull rect that clips
  // to just a single circle, and ensure just one circle is recorded.
  Element* div_element = GetElementById("div");
  div_element->setAttribute(html_names::kStyleAttr,
                            AtomicString("width: 100px; height: 200px;"));
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));

  // Adjust the div's width and height so that it no longer creates a cull rect
  // that clips to a sprite within the image, so the optimization in
  // `ImagePainter::PaintReplaced` does not kick in, and all circles are
  // recorded.
  div_element->removeAttribute(html_names::kStyleAttr);
  Compositor().BeginFrame();
  record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(4U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));
}

// Tests the culling of non-drawing items from a larger sprite sheet.
TEST_F(SVGImageSimTest, SpriteSheetNonDrawingCulling) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(
      "<style>"
      "  body { zoom: 2.5; }"
      "  #div {"
      "    width: 100px;"
      "    height: 100px;"
      "    background-image: url(\"data:image/svg+xml,"
      "      <svg xmlns='http://www.w3.org/2000/svg' width='100' height='300'>"
      "        <g mask='url(does_not_exist)'>"
      "          <circle cx='25' cy='50' r='10' fill='red'/>"
      "        </g>"
      "        <g transform='translate(50, 50)'>"
      "          <circle cx='0' cy='0' r='10' fill='red'/>"
      "        </g>"
      "        <g filter='blur(1px)'>"
      "          <circle cx='75' cy='50' r='10' fill='red'/>"
      "        </g>"
      "        <circle cx='50' cy='150' r='10' fill='green'/>"
      "        <g mask='url(does_not_exist)'>"
      "          <circle cx='25' cy='250' r='10' fill='red'/>"
      "        </g>"
      "        <g transform='translate(50, 250)'>"
      "          <circle cx='0' cy='0' r='10' fill='red'/>"
      "        </g>"
      "        <g filter='blur(1px)'>"
      "          <circle cx='75' cy='250' r='10' fill='red'/>"
      "        </g>"
      "      </svg>\");"
      "    background-position-y: -100px;"
      "    background-repeat: no-repeat;"
      "  }"
      "</style>"
      "<div id='div'></div>");

  Compositor().BeginFrame();

  // Only the green circle should be recorded and there should not be any
  // translation paint ops from the <g> elements used to position the red
  // circles.
  PaintRecord record = GetDocument().View()->GetPaintRecord();
  EXPECT_EQ(1U, CountPaintOpType(record, cc::PaintOpType::kDrawOval));
  EXPECT_EQ(0U, CountPaintOpType(record, cc::PaintOpType::kTranslate));
}

TEST_F(SVGImageTest, SVGImageForContainerRetainsSVGImage) {
  const bool kShouldPause = false;
  Load(base::span_from_cstring(R"SVG(
         <svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>
           <rect width='10' height='10' fill='blue'/>
         </svg>)SVG"),
       kShouldPause);

  auto container =
      SVGImageForContainer::Create(GetImage(), gfx::SizeF(100, 100), 1, nullptr,
                                   mojom::blink::PreferredColorScheme::kLight);
  ResetImage();
  SkBitmap bitmap =
      container->AsSkBitmapForCurrentFrame(kDoNotRespectImageOrientation);
  ASSERT_EQ(bitmap.width(), 100);
  ASSERT_EQ(bitmap.height(), 100);
  EXPECT_EQ(bitmap.getColor(50, 50), SK_ColorBLUE);
}

TEST_F(SVGImageSimTest, ElementSizeAndDefaultDestinationSizeWithViewSpec) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <img id="image" src="data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'><rect fill='blue' width='100' height='100'/></svg>#svgView(viewBox(0,0,50,25);transform(scale(1)))">
  )HTML");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  auto* image =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("image")));
  ASSERT_TRUE(image);
  EXPECT_EQ(gfx::SizeF(300, 150),
            image->ElementSize(gfx::SizeF(300, 300), kRespectImageOrientation));
  EXPECT_EQ(gfx::SizeF(300, 150),
            image->DefaultDestinationSize(gfx::SizeF(300, 300),
                                          kRespectImageOrientation));
}

TEST_F(SVGImageTest, DeferredShutdownDetachesChromeClientImmediately) {
  const bool kShouldPause = true;
  Load(base::span_from_cstring(kAnimatedDocument), kShouldPause);
  Persistent<SVGImageChromeClient> chrome_client =
      &GetImage().ChromeClientForTesting();

  PumpFrame();
  EXPECT_EQ(&GetImage(), chrome_client->GetImage());

  // Destroying SVGImage should synchronously detach SVGImageChromeClient
  // before the deferred IsolatedSVGDocumentHost::Shutdown() task runs.
  ResetImage();
  EXPECT_EQ(nullptr, chrome_client->GetImage());

  // Invoking SVGImageChromeClient entry points while Shutdown() is still
  // pending on CleanupTaskRunner must safely no-op.
  chrome_client->SuspendAnimation();
  chrome_client->ResumeAnimation();
  chrome_client->RestoreAnimationIfNeeded();
  chrome_client->SetDidEncounterXSL();

  test::RunPendingTasks();
}

TEST_F(SVGImageTest, AllowedDuringOuterSlotAssignmentRecalcForbiddenScope) {
  static constexpr char kUseDocument[] = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <rect id="r" width="100" height="100" fill="green"/>
      </defs>
      <use href="#r"/>
    </svg>
  )SVG";
  Load(base::span_from_cstring(kUseDocument), /*should_pause=*/false);

  SlotAssignmentRecalcForbiddenScope outer_forbid;
  ASSERT_TRUE(SlotAssignmentRecalcForbiddenScope::IsForbidden());
  PumpFrame();
  EXPECT_TRUE(SlotAssignmentRecalcForbiddenScope::IsForbidden());
}

TEST_F(SVGImageTest, PaintRecordForCurrentFrameForbidsScript) {
  class ScriptForbiddenLifecycleObserver final
      : public GarbageCollected<ScriptForbiddenLifecycleObserver>,
        public LocalFrameView::LifecycleNotificationObserver {
   public:
    void WillStartLifecycleUpdate(const LocalFrameView&) override {
      ++call_count_;
      was_script_forbidden_ = ScriptForbiddenScope::IsScriptForbidden();
    }
    void DidFinishLifecycleUpdate(const LocalFrameView&) override {}

    int CallCount() const { return call_count_; }
    bool WasScriptForbidden() const { return was_script_forbidden_; }

   private:
    int call_count_ = 0;
    bool was_script_forbidden_ = false;
  };

  static constexpr char kSimpleSvg[] = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <rect width="100" height="100" fill="green"/>
    </svg>
  )SVG";

  for (bool preserve : {false, true}) {
    SCOPED_TRACE(testing::Message() << "preserve=" << preserve);
    ScopedPreserveScriptForbiddenInLifecycleForTest flag(preserve);

    Load(base::span_from_cstring(kSimpleSvg), /*should_pause=*/false);
    auto* frame = To<LocalFrame>(GetImage().GetPageForTesting()->MainFrame());
    auto* observer = MakeGarbageCollected<ScriptForbiddenLifecycleObserver>();
    frame->View()->RegisterForLifecycleNotifications(observer);

    PumpFrame();

    EXPECT_EQ(observer->CallCount(), 1);
    EXPECT_EQ(observer->WasScriptForbidden(), preserve);
    frame->View()->UnregisterFromLifecycleNotifications(observer);
    ResetImage();
  }
}

TEST_F(SVGImageTest, IsolatedDocumentHostForbidsScriptDuringLoad) {
  static constexpr char kSvgWithDataImage[] = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="10" height="10">
      <image id="img" href="data:image/gif;base64,R0lGODdhCQAJAKEAAO6C7v8A/6Ag8AAAACwAAAAACQAJAAACFISPaWLhLhh4UNIQG81zswiGIlgAADs="/>
    </svg>
  )SVG";

  for (bool preserve : {false, true}) {
    SCOPED_TRACE(testing::Message() << "preserve=" << preserve);
    ScopedPreserveScriptForbiddenInLifecycleForTest flag(preserve);
    MemoryCache::Get()->EvictResources();

    scoped_refptr<SVGImage> image = SVGImage::CreateForTesting(nullptr);
    image->SetData(
        SharedBuffer::Create(base::span_from_cstring(kSvgWithDataImage)),
        /*all_data_received=*/true);

    // When PreserveScriptForbiddenInLifecycle is enabled,
    // IsolatedSVGDocumentHost enters ScriptForbiddenScope during setup,
    // suppressing FinishedParsing()'s ad-hoc microtask checkpoint so the nested
    // <image> loader microtask has not yet populated CachedImage().
    Document* svg_doc =
        To<LocalFrame>(image->GetPageForTesting()->MainFrame())->GetDocument();
    ASSERT_TRUE(svg_doc);
    auto* img =
        To<SVGImageElement>(svg_doc->getElementById(AtomicString("img")));
    ASSERT_TRUE(img);
    EXPECT_EQ(img->CachedImage() == nullptr, preserve);

    svg_doc->GetAgent().PerformMicrotaskCheckpoint();
    EXPECT_NE(img->CachedImage(), nullptr);
  }
}

TEST_F(SVGImageSimTest, ClearImageDefersSVGImageRelease) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimSubresourceRequest image_resource("https://example.com/image.svg",
                                       "image/svg+xml");

  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<img id="img" src="image.svg">)HTML");
  image_resource.Complete(
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="40">
              <rect width="40" height="40" fill="green"/>
            </svg>)SVG");
  Compositor().BeginFrame();

  auto* img =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("img")));
  ASSERT_TRUE(img);
  ImageResourceContent* content = img->CachedImage();
  ASSERT_TRUE(content);
  auto* svg_image = DynamicTo<SVGImage>(content->GetImage());
  ASSERT_TRUE(svg_image);
  Persistent<SVGImageChromeClient> chrome_client =
      &svg_image->ChromeClientForTesting();
  Persistent<LocalFrame> svg_frame =
      To<LocalFrame>(svg_image->GetPageForTesting()->MainFrame());
  ASSERT_TRUE(svg_frame);
  EXPECT_FALSE(svg_frame->IsDetached());

  // Clearing the image drops ImageResourceContent's reference, but the
  // SVGImage must stay alive on CleanupTaskRunner until the current task ends.
  EXPECT_EQ(
      ImageResourceContent::UpdateImageResult::kNoDecodeError,
      content->UpdateImage(nullptr, ResourceStatus::kLoadError,
                           ImageResourceContent::kClearImageAndNotifyObservers,
                           /*all_data_received=*/true, /*is_multipart=*/false));
  EXPECT_FALSE(content->HasImage());
  ASSERT_EQ(svg_image, chrome_client->GetImage());
  EXPECT_EQ(nullptr, svg_image->GetImageObserver());

  // Raw SVGImage* accesses during the same task must not UAF.
  EXPECT_EQ(PaintImage::CompletionState::kDone,
            svg_image->PaintImageForCurrentFrame().completion_state());

  // Verify that ReleaseOnCleanupTask() shuts down the document host
  // synchronously on the first CleanupTaskRunner task without posting a second
  // shutdown task behind this probe.
  bool probe_ran = false;
  bool detached_after_first_cleanup_task = false;
  ThreadScheduler::Current()->CleanupTaskRunner()->PostTask(
      FROM_HERE,
      blink::BindOnce(
          [](LocalFrame* frame, bool* ran, bool* detached) {
            *ran = true;
            *detached = frame->IsDetached();
          },
          WrapPersistent(svg_frame.Get()), blink::Unretained(&probe_ran),
          blink::Unretained(&detached_after_first_cleanup_task)));

  // Once CleanupTaskRunner runs, ReleaseOnCleanupTask() detaches
  // SVGImageChromeClient and shuts down the document host.
  test::RunPendingTasks();
  EXPECT_TRUE(probe_ran);
  EXPECT_TRUE(detached_after_first_cleanup_task);
  EXPECT_EQ(nullptr, chrome_client->GetImage());
}

TEST_F(SVGImageTest, ImageResourceContentDestructorDefersSVGImageRelease) {
  static constexpr char kStaticDocument[] =
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="40">
              <rect width="40" height="40" fill="green"/>
            </svg>)SVG";
  scoped_refptr<SVGImage> owned_image = SVGImage::CreateForTesting();
  owned_image->SetData(
      SharedBuffer::Create(base::span_from_cstring(kStaticDocument)),
      /*all_data_received=*/true);
  SVGImage* raw_svg_image = owned_image.get();
  Persistent<SVGImageChromeClient> chrome_client =
      &raw_svg_image->ChromeClientForTesting();

  WeakPersistent<ImageResourceContent> weak_content =
      ImageResourceContent::CreateLoaded(std::move(owned_image));
  ASSERT_TRUE(weak_content);

  // Sweeping ImageResourceContent must defer releasing SVGImage onto
  // CleanupTaskRunner rather than destroying it synchronously mid-sweep.
  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_EQ(nullptr, weak_content);
  ASSERT_EQ(raw_svg_image, chrome_client->GetImage());

  EXPECT_EQ(PaintImage::CompletionState::kDone,
            raw_svg_image->PaintImageForCurrentFrame().completion_state());

  test::RunPendingTasks();
  EXPECT_EQ(nullptr, chrome_client->GetImage());
}

TEST_F(SVGImageTest, ReleaseOnCleanupTaskKeepsSVGImageAliveWithExtraRef) {
  static constexpr char kStaticDocument[] =
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="40">
              <rect width="40" height="40" fill="green"/>
            </svg>)SVG";
  scoped_refptr<SVGImage> extra_ref = SVGImage::CreateForTesting();
  extra_ref->SetData(
      SharedBuffer::Create(base::span_from_cstring(kStaticDocument)),
      /*all_data_received=*/true);
  Persistent<SVGImageChromeClient> chrome_client =
      &extra_ref->ChromeClientForTesting();

  WeakPersistent<ImageResourceContent> weak_content =
      ImageResourceContent::CreateLoaded(extra_ref);
  ASSERT_TRUE(weak_content);

  // Sweeping ImageResourceContent queues ReleaseOnCleanupTask, which must not
  // tear down the SVGImage while another reference is still held.
  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_EQ(nullptr, weak_content);
  test::RunPendingTasks();

  ASSERT_EQ(extra_ref.get(), chrome_client->GetImage());
  EXPECT_EQ(PaintImage::CompletionState::kDone,
            extra_ref->PaintImageForCurrentFrame().completion_state());

  // Dropping the final reference tears down the SVGImage cleanly.
  extra_ref.reset();
  test::RunPendingTasks();
  EXPECT_EQ(nullptr, chrome_client->GetImage());
}

TEST_F(SVGImageSimTest, AdImageNotifyFinishedDoesNotPaintSVGImage) {
  LoadURL("about:blank");
  Compositor().BeginFrame();

  Element* body = GetDocument().body();
  body->SetIsAdRelated(NoProvenance{});

  scoped_refptr<SVGImage> svg_image = SVGImage::CreateForTesting();
  svg_image->SetData(
      SharedBuffer::Create(base::span_from_cstring(
          "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'/>")),
      /*all_data_received=*/true);
  Document* svg_document =
      To<LocalFrame>(svg_image->GetPageForTesting()->MainFrame())
          ->GetDocument();
  ASSERT_LT(svg_document->Lifecycle().GetState(),
            DocumentLifecycle::kPaintClean);

  body->GetLayoutObject()->ImageNotifyFinished(
      ImageResourceContent::CreateLoaded(svg_image));

  EXPECT_LT(svg_document->Lifecycle().GetState(),
            DocumentLifecycle::kPaintClean);
}

TEST_F(SVGImageTest, CreateViewInfoStripsFragmentDirective) {
  static constexpr char kViewDocument[] = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 100">
      <view id="named-view" viewBox="100 0 100 100"/>
      <view id="view-with:~:in-id" viewBox="100 0 100 100"/>
      <view id=":~:directive-only" viewBox="50 0 50 100"/>
    </svg>
  )SVG";
  Load(base::span_from_cstring(kViewDocument), /*should_pause=*/false);

  const KURL url_with_directive(
      "https://example.com/icons.svg#named-view:~:text=foo");
  const SVGImageViewInfo* view_info =
      SVGImageForContainer::CreateViewInfo(GetImage(), url_with_directive);
  ASSERT_TRUE(view_info);
  ASSERT_TRUE(view_info->ViewSpec());
  ASSERT_TRUE(view_info->Target());
  EXPECT_EQ("named-view", view_info->Target()->GetIdAttribute());

  // Strip the literal ":~:" directive before percent-decoding "%3A~%3A".
  const SVGImageViewInfo* view_info_with_encoded_delimiter =
      SVGImageForContainer::CreateViewInfo(
          GetImage(), KURL("https://example.com/"
                           "icons.svg#view-with%3A~%3Ain-id:~:text=foo"));
  ASSERT_TRUE(view_info_with_encoded_delimiter);
  ASSERT_TRUE(view_info_with_encoded_delimiter->ViewSpec());
  ASSERT_TRUE(view_info_with_encoded_delimiter->Target());
  EXPECT_EQ("view-with:~:in-id",
            view_info_with_encoded_delimiter->Target()->GetIdAttribute());

  // Stripping the directive leaves an empty fragment, so it must not match
  // ":~:directive-only".
  EXPECT_EQ(
      nullptr,
      SVGImageForContainer::CreateViewInfo(
          GetImage(), KURL("https://example.com/icons.svg#:~:directive-only")));

  ScopedSvgImageStripFragmentDirectiveForTest strip_fragment_directive(
      /*enabled=*/false);
  EXPECT_EQ(nullptr, SVGImageForContainer::CreateViewInfo(GetImage(),
                                                          url_with_directive));
}

}  // namespace blink
