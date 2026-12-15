// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/resize_observer/resize_observer.h"

#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/bindings/core/v8/frozen_array.h"
#include "third_party/blink/renderer/bindings/core/v8/sanitize_script_errors.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_gc_controller.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_resize_observer_options.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/geometry/dom_rect_read_only.h"
#include "third_party/blink/renderer/core/resize_observer/resize_observation.h"
#include "third_party/blink/renderer/core/resize_observer/resize_observer_box_options.h"
#include "third_party/blink/renderer/core/resize_observer/resize_observer_controller.h"
#include "third_party/blink/renderer/core/resize_observer/resize_observer_size.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/script_fetch_options.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

namespace {

class TestResizeObserverDelegate : public ResizeObserver::Delegate {
 public:
  explicit TestResizeObserverDelegate(LocalDOMWindow& window)
      : window_(window), call_count_(0) {}
  void OnResize(
      const HeapVector<Member<ResizeObserverEntry>>& entries) override {
    call_count_++;
  }
  ExecutionContext* GetExecutionContext() const { return window_.Get(); }
  int CallCount() const { return call_count_; }

  void Trace(Visitor* visitor) const override {
    ResizeObserver::Delegate::Trace(visitor);
    visitor->Trace(window_);
  }

 private:
  Member<LocalDOMWindow> window_;
  int call_count_;
};

}  // namespace

/* Testing:
 * getTargetSize
 * setTargetSize
 * oubservationSizeOutOfSync == false
 * modify target size
 * oubservationSizeOutOfSync == true
 */
class ResizeObserverUnitTest : public SimTest {};

TEST_F(ResizeObserverUnitTest, ResizeObserverDOMContentBoxAndSVG) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Write(R"HTML(
    <div id='domTarget' style='width:100px;height:100px'>yo</div>
    <svg height='200' width='200'>
    <circle id='svgTarget' cx='100' cy='100' r='100'/>
    </svg>
  )HTML");
  main_resource.Finish();

  ResizeObserver::Delegate* delegate =
      MakeGarbageCollected<TestResizeObserverDelegate>(Window());
  ResizeObserver* observer = ResizeObserver::Create(&Window(), delegate);
  Element* dom_target = GetElementById("domTarget");
  Element* svg_target = GetElementById("svgTarget");
  ResizeObservation* dom_observation = MakeGarbageCollected<ResizeObservation>(
      dom_target, observer, ResizeObserverBoxOptions::kContentBox);
  ResizeObservation* svg_observation = MakeGarbageCollected<ResizeObservation>(
      svg_target, observer, ResizeObserverBoxOptions::kContentBox);

  // Initial observation is out of sync
  ASSERT_TRUE(dom_observation->ObservationSizeOutOfSync());
  ASSERT_TRUE(svg_observation->ObservationSizeOutOfSync());

  // Target size is correct
  gfx::SizeF size = dom_observation->ComputeTargetSize();
  ASSERT_EQ(size.width(), 100);
  ASSERT_EQ(size.height(), 100);
  dom_observation->SetObservationSize(size);

  size = svg_observation->ComputeTargetSize();
  ASSERT_EQ(size.width(), 200);
  ASSERT_EQ(size.height(), 200);
  svg_observation->SetObservationSize(size);

  // Target size is in sync
  ASSERT_FALSE(dom_observation->ObservationSizeOutOfSync());
  ASSERT_FALSE(svg_observation->ObservationSizeOutOfSync());

  // Target depths
  ASSERT_EQ(svg_observation->TargetDepth() - dom_observation->TargetDepth(),
            (size_t)1);
}

TEST_F(ResizeObserverUnitTest, ResizeObserverDOMBorderBox) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Write(R"HTML(
    <div id='domBorderTarget' style='width:100px;height:100px;padding:5px'>
      yoyo
    </div>
  )HTML");
  main_resource.Finish();

  ResizeObserver::Delegate* delegate =
      MakeGarbageCollected<TestResizeObserverDelegate>(Window());
  ResizeObserver* observer = ResizeObserver::Create(&Window(), delegate);
  Element* dom_border_target = GetElementById("domBorderTarget");
  auto* dom_border_observation = MakeGarbageCollected<ResizeObservation>(
      dom_border_target, observer, ResizeObserverBoxOptions::kBorderBox);

  // Initial observation is out of sync
  ASSERT_TRUE(dom_border_observation->ObservationSizeOutOfSync());

  // Target size is correct
  gfx::SizeF size = dom_border_observation->ComputeTargetSize();
  ASSERT_EQ(size.width(), 110);
  ASSERT_EQ(size.height(), 110);
  dom_border_observation->SetObservationSize(size);

  // Target size is in sync
  ASSERT_FALSE(dom_border_observation->ObservationSizeOutOfSync());
}

TEST_F(ResizeObserverUnitTest, ResizeObserverDOMDevicePixelContentBox) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Write(R"HTML(
    <div id='domTarget' style='width:100px;height:100px'>yo</div>
    <svg height='200' width='200'>
      <div style='zoom:3;'>
        <div id='domDPTarget' style='width:50px;height:30px'></div>
      </div>
    </svg>
  )HTML");
  main_resource.Finish();

  ResizeObserver::Delegate* delegate =
      MakeGarbageCollected<TestResizeObserverDelegate>(Window());
  ResizeObserver* observer = ResizeObserver::Create(&Window(), delegate);
  Element* dom_target = GetElementById("domTarget");
  Element* dom_dp_target = GetElementById("domDPTarget");

  auto* dom_dp_nested_observation = MakeGarbageCollected<ResizeObservation>(
      dom_dp_target, observer,
      ResizeObserverBoxOptions::kDevicePixelContentBox);
  auto* dom_dp_observation = MakeGarbageCollected<ResizeObservation>(
      dom_target, observer, ResizeObserverBoxOptions::kDevicePixelContentBox);

  // Initial observation is out of sync
  ASSERT_TRUE(dom_dp_observation->ObservationSizeOutOfSync());
  ASSERT_TRUE(dom_dp_nested_observation->ObservationSizeOutOfSync());

  // Target size is correct
  gfx::SizeF size = dom_dp_observation->ComputeTargetSize();
  ASSERT_EQ(size.width(), 100);
  ASSERT_EQ(size.height(), 100);
  dom_dp_observation->SetObservationSize(size);

  size = dom_dp_nested_observation->ComputeTargetSize();
  ASSERT_EQ(size.width(), 150);
  ASSERT_EQ(size.height(), 90);
  dom_dp_nested_observation->SetObservationSize(size);

  // Target size is in sync
  ASSERT_FALSE(dom_dp_observation->ObservationSizeOutOfSync());
  ASSERT_FALSE(dom_dp_nested_observation->ObservationSizeOutOfSync());
}

// Test whether a new observation is created when an observation's
// observed box is changed
TEST_F(ResizeObserverUnitTest, TestBoxOverwrite) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Write(R"HTML(
    <div id='domTarget' style='width:100px;height:100px'>yo</div>
    <svg height='200' width='200'>
    <circle id='svgTarget' cx='100' cy='100' r='100'/>
    </svg>
  )HTML");
  main_resource.Finish();

  ResizeObserverOptions* border_box_option = ResizeObserverOptions::Create();
  border_box_option->setBox(V8ResizeObserverBoxOptions::Enum::kBorderBox);

  ResizeObserver::Delegate* delegate =
      MakeGarbageCollected<TestResizeObserverDelegate>(Window());
  ResizeObserver* observer = ResizeObserver::Create(&Window(), delegate);
  Element* dom_target = GetElementById("domTarget");

  // Assert no observations (depth returned is kDepthBottom)
  size_t min_observed_depth = ResizeObserverController::kDepthBottom;
  ASSERT_EQ(observer->GatherObservations(0), min_observed_depth);
  observer->observe(dom_target);

  // 3 is Depth of observed element
  ASSERT_EQ(observer->GatherObservations(0), (size_t)3);
  observer->observe(dom_target, border_box_option);
  // Active observations should be empty and GatherObservations should run
  ASSERT_EQ(observer->GatherObservations(0), (size_t)3);
}

// Test that default content rect, content box, and border box are created when
// a non box target's entry is made
TEST_F(ResizeObserverUnitTest, TestNonBoxTarget) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Write(R"HTML(
    <span id='domTarget'>yo</div>
  )HTML");
  main_resource.Finish();

  ResizeObserverOptions* border_box_option = ResizeObserverOptions::Create();
  border_box_option->setBox(V8ResizeObserverBoxOptions::Enum::kBorderBox);

  Element* dom_target = GetElementById("domTarget");

  auto* entry = MakeGarbageCollected<ResizeObserverEntry>(dom_target);

  EXPECT_EQ(entry->contentRect()->width(), 0);
  EXPECT_EQ(entry->contentRect()->height(), 0);
  EXPECT_EQ(entry->contentBoxSize().at(0)->inlineSize(), 0);
  EXPECT_EQ(entry->contentBoxSize().at(0)->blockSize(), 0);
  EXPECT_EQ(entry->borderBoxSize().at(0)->inlineSize(), 0);
  EXPECT_EQ(entry->borderBoxSize().at(0)->blockSize(), 0);
  EXPECT_EQ(entry->devicePixelContentBoxSize().at(0)->inlineSize(), 0);
  EXPECT_EQ(entry->devicePixelContentBoxSize().at(0)->blockSize(), 0);
}

TEST_F(ResizeObserverUnitTest, TestMemoryLeaks) {
  ResizeObserverController& controller =
      *ResizeObserverController::From(Window());
  const HeapLinkedHashSet<WeakMember<ResizeObserver>>& observers =
      controller.Observers();
  ASSERT_EQ(observers.size(), 0U);

  //
  // Test whether ResizeObserver is kept alive by direct JS reference
  //
  ClassicScript::CreateUnspecifiedScript(
      "var ro = new ResizeObserver( entries => {});")
      ->RunScript(&Window());
  ASSERT_EQ(observers.size(), 1U);
  ClassicScript::CreateUnspecifiedScript("ro = undefined;")
      ->RunScript(&Window());
  ThreadState::Current()->CollectAllGarbageForTesting();
  WebHeap::CollectAllGarbageForTesting();
  ASSERT_EQ(observers.empty(), true);

  //
  // Test whether ResizeObserver is kept alive by an Element
  //
  ClassicScript::CreateUnspecifiedScript(
      "var ro = new ResizeObserver( () => {});"
      "var el = document.createElement('div');"
      "ro.observe(el);"
      "ro = undefined;")
      ->RunScript(&Window());
  ASSERT_EQ(observers.size(), 1U);
  ThreadState::Current()->CollectAllGarbageForTesting();
  WebHeap::CollectAllGarbageForTesting();
  ASSERT_EQ(observers.size(), 1U);
  ClassicScript::CreateUnspecifiedScript("el = undefined;")
      ->RunScript(&Window());
  ThreadState::Current()->CollectAllGarbageForTesting();
  WebHeap::CollectAllGarbageForTesting();
  ASSERT_EQ(observers.empty(), true);
}

TEST_F(ResizeObserverUnitTest,
       PendingNotificationDeferredUnderOuterScriptForbiddenScope) {
  ResizeView(gfx::Size(800, 600));
  for (bool preserve : {false, true}) {
    SCOPED_TRACE(testing::Message() << "preserve=" << preserve);
    ScopedPreserveScriptForbiddenInLifecycleForTest flag(preserve);
    ConsoleMessages().clear();

    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(R"HTML(
      <!doctype html>
      <div id="target" style="width: 100px; height: 100px"></div>
      <script>
        window.resizeCount = 0;
        const ro = new ResizeObserver(() => {
          window.resizeCount++;
          document.title = 'count=' + window.resizeCount;
        });
        ro.observe(document.getElementById('target'));
      </script>
    )HTML");

    // Also observe with an internal C++ ResizeObserver::Delegate, which does
    // not execute author script and should still run when script is forbidden.
    auto* delegate = MakeGarbageCollected<TestResizeObserverDelegate>(Window());
    ResizeObserver* internal_observer =
        ResizeObserver::Create(&Window(), delegate);
    internal_observer->observe(GetElementById("target"));

    {
      ScriptForbiddenScope forbid_script;
      Compositor().BeginFrame();
      EXPECT_EQ(delegate->CallCount(), 1);
      if (preserve) {
        EXPECT_TRUE(GetDocument().title().empty());
      } else {
        EXPECT_EQ(GetDocument().title(), "count=1");
      }
    }
    // With preserve=true, NotifyResizeObservers() must schedule a follow-up
    // frame for the deferred script observations.
    EXPECT_EQ(Compositor().NeedsBeginFrame(), preserve);

    if (preserve) {
      // On the next clean frame, the deferred JS observation is delivered
      // without re-firing the already-delivered C++ delegate.
      Compositor().BeginFrame();
      EXPECT_EQ(delegate->CallCount(), 1);
      EXPECT_EQ(GetDocument().title(), "count=1");
      EXPECT_FALSE(Compositor().NeedsBeginFrame());
    }
    EXPECT_TRUE(ConsoleMessages().empty());
  }
}

TEST_F(ResizeObserverUnitTest,
       LoopLimitErrorDeferredUnderOuterScriptForbiddenScope) {
  class ResizingDelegate final : public ResizeObserver::Delegate {
   public:
    explicit ResizingDelegate(Element* element_to_resize)
        : element_to_resize_(element_to_resize) {}

    void OnResize(
        const HeapVector<Member<ResizeObserverEntry>>& entries) override {
      if (!did_resize_ && element_to_resize_) {
        did_resize_ = true;
        element_to_resize_->setAttribute(
            html_names::kStyleAttr, AtomicString("width: 200px; height: 50px"));
      }
    }

    void Trace(Visitor* visitor) const override {
      ResizeObserver::Delegate::Trace(visitor);
      visitor->Trace(element_to_resize_);
    }

   private:
    Member<Element> element_to_resize_;
    bool did_resize_ = false;
  };

  ResizeView(gfx::Size(800, 600));
  ConsoleMessages().clear();

  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <div id="outer" style="width: 100px; height: 50px">
      <div id="inner" style="width: 50px; height: 50px"></div>
    </div>
    <script>
      window.errorCount = 0;
      window.addEventListener('error', () => {
        window.errorCount++;
        document.title = 'error=' + window.errorCount;
      });
    </script>
  )HTML");

  // Observing #inner at a deeper depth and resizing its shallower ancestor
  // #outer triggers SkippedObservations() (the ResizeObserver loop limit).
  Element* outer = GetElementById("outer");
  Element* inner = GetElementById("inner");
  auto* outer_delegate =
      MakeGarbageCollected<TestResizeObserverDelegate>(Window());
  auto* inner_delegate = MakeGarbageCollected<ResizingDelegate>(outer);
  ResizeObserver::Create(&Window(), outer_delegate)->observe(outer);
  ResizeObserver::Create(&Window(), inner_delegate)->observe(inner);

  {
    ScriptForbiddenScope forbid_script;
    Compositor().BeginFrame();
  }

  // Must not crash or fire window.onerror while script is forbidden, and must
  // schedule a follow-up frame for the skipped observation.
  EXPECT_TRUE(GetDocument().title().empty());
  EXPECT_TRUE(Compositor().NeedsBeginFrame());

  // On the subsequent clean frame, #outer's deferred observation delivers.
  Compositor().BeginFrame();
  EXPECT_EQ(outer_delegate->CallCount(), 2);
}

}  // namespace blink
