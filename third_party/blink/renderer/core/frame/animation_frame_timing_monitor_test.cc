// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/animation_frame_timing_monitor.h"

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/web/web_lifecycle_update.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/core_probe_sink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/scripted_animation_controller.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/page/scoped_page_pauser.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/timing/animation_frame_timing_info.h"
#include "third_party/blink/renderer/platform/bindings/lazy_source_location.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/widget/widget_base_client.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

class FakeAnimationFrameTimingMonitorClient final
    : public GarbageCollected<FakeAnimationFrameTimingMonitorClient>,
      public AnimationFrameTimingMonitor::Client {
 public:
  void ReportLongTaskTiming(base::TimeTicks,
                            base::TimeTicks,
                            ExecutionContext*) override {}
  bool ShouldReportLongAnimationFrameTiming() const override { return true; }
  bool RequestedMainFramePending() override { return true; }
  ukm::UkmRecorder* MainFrameUkmRecorder() override { return nullptr; }
  ukm::SourceId MainFrameUkmSourceId() override {
    return ukm::kInvalidSourceId;
  }
};

class ScopedMonitor {
 public:
  ScopedMonitor()
      : client_(MakeGarbageCollected<FakeAnimationFrameTimingMonitorClient>()),
        monitor_(MakeGarbageCollected<AnimationFrameTimingMonitor>(
            *client_,
            /*sink=*/nullptr)) {}
  ~ScopedMonitor() { monitor_->Shutdown(); }

  AnimationFrameTimingMonitor* operator->() const { return monitor_.Get(); }

 private:
  Persistent<FakeAnimationFrameTimingMonitorClient> client_;
  Persistent<AnimationFrameTimingMonitor> monitor_;
};

}  // namespace

class AnimationFrameTimingMonitorTest : public SimTest {
 protected:
  void LoadEmptyDocument() {
    SimRequest main_resource("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    main_resource.Complete("<!doctype html>");
    Compositor().BeginFrame();
  }

  void TestAttribution(const String& url, const bool expected_presence) {
    constexpr char kHTMLString[] = R"HTML(
        <div id='update'></div>
        <script>
          let result = '';

          new PerformanceObserver((list) => {
            const entries = list.getEntries();
            const has_attribution =
                entries.length > 0 &&
                entries.every(({ scripts }) =>
                  scripts.length > 0 &&
                  scripts.every(({ sourceURL }) => sourceURL === location.href)
                );
            result = has_attribution ? 'YES' : 'NO';
          }).observe({entryTypes: ['long-animation-frame']});

          // Produce a long animation frame
          requestAnimationFrame(() => {
            const before = performance.now();
            document.querySelector('#update').innerHTML = 'Update';
            while (performance.now() < (before + 60)) {}
            requestAnimationFrame(() => {});
          });
        </script>
      )HTML";

    constexpr char kPollScript[] = R"JS(
        result;
      )JS";

    SimRequest main_resource(url, "text/html");
    LoadURL(url);
    main_resource.Complete(kHTMLString);

    // Produce two frames
    for (int i = 0; i < 2; i++) {
      Compositor().BeginFrame();
      test::RunPendingTasks();
    }

    WebScriptSource source = WebScriptSource(WebString::FromUtf8(kPollScript));
    v8::Isolate* isolate = Window().GetIsolate();

    auto get_result = [&]() -> String {
      v8::HandleScope handle_scope(isolate);
      v8::Local<v8::Value> result =
          MainFrame().ExecuteScriptAndReturnValue(source);
      return ToCoreString(isolate, result.As<v8::String>());
    };

    // The long-animation-frame event is emitted asynchronously
    EXPECT_TRUE(base::test::RunUntil([&]() { return get_result() != ""; }));

    EXPECT_EQ(get_result(), expected_presence ? "YES" : "NO");
  }

  void TestAttributionWithFeatureFlag(const String& url,
                                      const bool expected_presence) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(kAlwaysLogLOAFURL);

    TestAttribution(url, expected_presence);
  }
};

TEST_F(AnimationFrameTimingMonitorTest,
       HttpHasScriptAttributionWithoutFeatureFlag) {
  TestAttribution("http://example.com", true);
}

TEST_F(AnimationFrameTimingMonitorTest,
       HttpHasScriptAttributionWithFeatureFlag) {
  TestAttributionWithFeatureFlag("http://example.com", true);
}

TEST_F(AnimationFrameTimingMonitorTest,
       HttpsHasScriptAttributionWithoutFeatureFlag) {
  TestAttribution("https://example.com", true);
}

TEST_F(AnimationFrameTimingMonitorTest,
       HttpsHasScriptAttributionWithFeatureFlag) {
  TestAttributionWithFeatureFlag("https://example.com", true);
}

TEST_F(AnimationFrameTimingMonitorTest,
       FileDoesNotHaveScriptAttributionWithoutFeatureFlag) {
  TestAttribution("file:///path/to/file.html", false);
}

TEST_F(AnimationFrameTimingMonitorTest,
       FileHasScriptAttributionWithFeatureFlag) {
  TestAttributionWithFeatureFlag("file:///path/to/file.html", true);
}

TEST_F(AnimationFrameTimingMonitorTest,
       CustomProtocolDoesNotHaveScriptAttributionWithoutFeatureFlag) {
  TestAttribution("custom://example.com", false);
}

TEST_F(AnimationFrameTimingMonitorTest,
       CustomProtocolHasScriptAttributionWithFeatureFlag) {
  TestAttributionWithFeatureFlag("custom://example.com", true);
}

TEST_F(AnimationFrameTimingMonitorTest,
       DetachChildLocalRootDuringFrameRelatedTask) {
  InitializeRemote();
  LocalFrame* frame = LocalFrameRoot().GetFrame();
  CoreProbeSink* probe_sink = frame->GetProbeSink();
  ASSERT_TRUE(probe_sink->HasAnimationFrameTimingMonitors());

  {
    probe::FrameRelatedTask probe(frame->DomWindow());
    constexpr char kLongScript[] = R"JS(
      const start = performance.now();
      while (performance.now() - start < 60) {}
    )JS";
    LocalFrameRoot().ExecuteScript(
        WebScriptSource(WebString::FromUtf8(kLongScript)));

    LocalFrameRoot().Detach();
    EXPECT_FALSE(probe_sink->HasAnimationFrameTimingMonitors());
  }
}

// TODO(crbug.com/587574574): Re-enable once flaky LoAF script leak is fixed.
TEST_F(AnimationFrameTimingMonitorTest,
       DISABLED_CrossOriginLivePromiseSettlementNotExposed) {
  SimRequest::Params params;
  params.response_http_headers.insert("Origin-Agent-Cluster", "?0");

  SimRequest main_resource("https://a.example.com/main.html", "text/html",
                           params);
  SimRequest child_resource("https://b.example.com/child.html", "text/html",
                            params);

  LoadURL("https://a.example.com/main.html");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <script>
      window.loafObserved = false;
      window.leakedScripts = '';
      new PerformanceObserver((list) => {
        for (const entry of list.getEntries()) {
          window.loafObserved = true;
          for (const s of entry.scripts) {
            window.leakedScripts += s.sourceURL + '|' + s.invoker + ';';
          }
        }
      }).observe({type: 'long-animation-frame'});

      function tick() {
        requestAnimationFrame(tick);
      }
      requestAnimationFrame(tick);
    </script>
    <iframe src="https://b.example.com/child.html"></iframe>
  )HTML");
  child_resource.Complete("<!doctype html><p>cross-origin child</p>");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  LocalFrame* main_frame = MainFrame().GetFrame();
  auto* child_frame = DynamicTo<LocalFrame>(main_frame->Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  ASSERT_EQ(main_frame->GetProbeSink(), child_frame->GetProbeSink());

  // Settle a promise belonging to the cross-origin child inside a long task
  // attributed to the main frame.
  {
    probe::FrameRelatedTask probe(main_frame->DomWindow());
    probe::WillHandlePromise(child_frame->DomWindow(),
                             ToScriptStateForMainWorld(child_frame),
                             /*resolving=*/false, "Window", "fetch",
                             MakeGarbageCollected<LazySourceLocation>(
                                 "https://b.example.com/victim.js"));
    const base::TimeTicks start = base::TimeTicks::Now();
    while (base::TimeTicks::Now() - start < base::Milliseconds(60)) {
    }
  }

  for (int i = 0; i < 2; i++) {
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }

  v8::Isolate* isolate = Window().GetIsolate();
  auto eval_string = [&](const char* script) -> String {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> result = MainFrame().ExecuteScriptAndReturnValue(
        WebScriptSource(WebString::FromUtf8(script)));
    return ToCoreString(isolate, result.As<v8::String>());
  };

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return eval_string("String(window.loafObserved)") == "true"; }));
  EXPECT_EQ(eval_string("window.leakedScripts"), "");
}

TEST_F(AnimationFrameTimingMonitorTest,
       CrossOriginPromiseRejectOnParserDetachNotExposed) {
  SimRequest::Params params;
  params.response_http_headers.insert("Origin-Agent-Cluster", "?0");

  SimRequest main_resource("https://a.example.com/main.html", "text/html",
                           params);
  SimRequest child_resource("https://b.example.com/victim.html", "text/html",
                            params);
  KURL pending_fetch_url("https://b.example.com/longpoll");
  url_test_helpers::RegisterMockedURLLoad(pending_fetch_url, "");

  LoadURL("https://a.example.com/main.html");
  main_resource.Write(R"HTML(
    <!doctype html>
    <body>
    <script>
      window.detachLoafObserved = false;
      window.detachReferenceTime = -1;
      window.leakedScripts = '';
      new PerformanceObserver((list) => {
        for (const entry of list.getEntries()) {
          if (window.detachReferenceTime >= 0 &&
              entry.startTime <= window.detachReferenceTime &&
              window.detachReferenceTime <= entry.startTime + entry.duration) {
            window.detachLoafObserved = true;
            for (const s of entry.scripts) {
              if (s.sourceURL.includes('b.example.com')) {
                window.leakedScripts += s.sourceURL + '|' + s.invoker + ';';
              }
            }
          }
        }
      }).observe({type: 'long-animation-frame'});

      function tick() {
        requestAnimationFrame(tick);
      }
      requestAnimationFrame(tick);
    </script>
    <b><p><iframe src="https://b.example.com/victim.html"></iframe>
  )HTML");

  child_resource.Complete(R"HTML(
    <!doctype html>
    <script>
      fetch('https://b.example.com/longpoll');
    </script>
  )HTML");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  // Stream chunk 2 inside a FrameRelatedTask attributed to the main frame so
  // that the adoption-agency reparent detaches the cross-origin iframe at
  // script depth 0 and OnMainThreadTaskCompleted runs for the main frame.
  {
    probe::FrameRelatedTask probe(MainFrame().GetFrame()->DomWindow());
    main_resource.Write(R"HTML(</b><script>
      const t0 = performance.now();
      while (performance.now() - t0 < 30) {}
      window.detachReferenceTime = performance.now();
      while (performance.now() - t0 < 65) {}
    </script>)HTML");
    main_resource.Finish();
  }
  test::RunPendingTasks();

  for (int i = 0; i < 2; i++) {
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }

  v8::Isolate* isolate = Window().GetIsolate();
  auto eval_string = [&](const char* script) -> String {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> result = MainFrame().ExecuteScriptAndReturnValue(
        WebScriptSource(WebString::FromUtf8(script)));
    return ToCoreString(isolate, result.As<v8::String>());
  };

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return eval_string("String(window.detachLoafObserved)") == "true";
  }));
  EXPECT_EQ(eval_string("window.leakedScripts"), "");

  url_test_helpers::RegisterMockedURLUnregister(pending_fetch_url);
}

TEST_F(AnimationFrameTimingMonitorTest,
       SameOriginChildPromiseAttributedToChildWindow) {
  SimRequest main_resource("https://a.example.com/main.html", "text/html");
  SimRequest child_resource("https://a.example.com/child.html", "text/html");

  LoadURL("https://a.example.com/main.html");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="child" src="https://a.example.com/child.html"></iframe>
    <script>
      window.promiseAttribution = '';
      new PerformanceObserver((list) => {
        for (const entry of list.getEntries()) {
          for (const s of entry.scripts) {
            if (s.invokerType === 'resolve-promise') {
              const isChild =
                  s.window === document.getElementById('child').contentWindow;
              window.promiseAttribution =
                  s.windowAttribution + '|' + isChild + '|' + s.sourceURL;
            }
          }
        }
      }).observe({type: 'long-animation-frame'});

      function tick() {
        requestAnimationFrame(tick);
      }
      requestAnimationFrame(tick);
    </script>
  )HTML");
  child_resource.Complete("<!doctype html><p>same-origin child</p>");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  LocalFrame* main_frame = MainFrame().GetFrame();
  auto* child_frame = DynamicTo<LocalFrame>(main_frame->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  {
    probe::FrameRelatedTask probe(main_frame->DomWindow());
    probe::WillHandlePromise(child_frame->DomWindow(),
                             ToScriptStateForMainWorld(child_frame),
                             /*resolving=*/true, "Window", "fetch",
                             MakeGarbageCollected<LazySourceLocation>(
                                 "https://a.example.com/child.js"));
    const base::TimeTicks start = base::TimeTicks::Now();
    while (base::TimeTicks::Now() - start < base::Milliseconds(60)) {
    }
  }

  for (int i = 0; i < 2; i++) {
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }

  v8::Isolate* isolate = Window().GetIsolate();
  auto eval_string = [&](const char* script) -> String {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> result = MainFrame().ExecuteScriptAndReturnValue(
        WebScriptSource(WebString::FromUtf8(script)));
    return ToCoreString(isolate, result.As<v8::String>());
  };

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return eval_string("window.promiseAttribution") != ""; }));
  EXPECT_EQ(eval_string("window.promiseAttribution"),
            "descendant|true|https://a.example.com/child.js");
}

TEST_F(AnimationFrameTimingMonitorTest,
       NestedRenderingDuringContextPauseIgnored) {
  LoadEmptyDocument();

  LocalFrame* frame = MainFrame().GetFrame();
  LocalDOMWindow& window = *frame->DomWindow();
  WebFrameWidgetImpl& widget = GetWebFrameWidget();

  const base::TimeTicks t0 = base::TimeTicks::Now() - base::Milliseconds(200);
  const base::TimeTicks t1 = t0 + base::Milliseconds(60);
  GetDocument()
      .GetTaskRunner(TaskType::kInternalTest)
      ->PostTask(FROM_HERE,
                 blink::BindOnce(
                     [](cc::LayerTreeHost* layer_tree_host,
                        WebFrameWidgetImpl* widget, LocalFrame* frame,
                        base::TimeTicks start, base::TimeTicks end) {
                       layer_tree_host->SetNeedsAnimate();
                       widget->OnTaskCompletedForFrame(start, end, frame);
                     },
                     blink::Unretained(Compositor().LayerTreeHost()),
                     WrapPersistent(&widget), WrapPersistent(frame), t0, t1));
  test::RunPendingTasks();

  viz::BeginFrameArgs nested_args;
  nested_args.frame_id = viz::BeginFrameId(/*source_id=*/2,
                                           /*sequence_number=*/20);
  nested_args.frame_time = base::TimeTicks::Now();

  viz::BeginFrameArgs outer_args;
  outer_args.frame_id = viz::BeginFrameId(/*source_id=*/1,
                                          /*sequence_number=*/10);
  outer_args.frame_time = nested_args.frame_time;

  // Paused nested rendering before an outer BeginMainFrame (kPendingFrame) must
  // be ignored and leave the pending frame and widget render state untouched.
  {
    ScopedPagePauser pauser(window.GetIsolate());
    ASSERT_TRUE(window.IsContextPaused());
    widget.BeginMainFrame(nested_args);
    EXPECT_TRUE(widget.CurrentStyleAndLayoutStartTime().is_null());
    widget.UpdateLifecycle(WebLifecycleUpdate::kAll,
                           DocumentUpdateReason::kTest);
    EXPECT_EQ(widget.RecordRenderingUpdateEndTime(base::TimeTicks::Now()),
              nullptr);
    static_cast<WidgetBaseClient&>(widget).DidBeginMainFrame();
  }
  EXPECT_TRUE(widget.CurrentStyleAndLayoutStartTime().is_null());
  EXPECT_NE(widget.LastBeginMainFrameSourceId(),
            nested_args.frame_id.source_id);

  const base::TimeTicks before_outer_bmf = base::TimeTicks::Now();
  widget.BeginMainFrame(outer_args);
  const base::TimeTicks after_outer_bmf = base::TimeTicks::Now();
  EXPECT_TRUE(widget.CurrentStyleAndLayoutStartTime().is_null());
  EXPECT_EQ(widget.LastBeginMainFrameSourceId(), outer_args.frame_id.source_id);

  // Paused nested rendering while already in kRenderingFrame must neither
  // overwrite outer frame metadata nor transition out of kRenderingFrame.
  {
    ScopedPagePauser pauser(window.GetIsolate());
    ASSERT_TRUE(window.IsContextPaused());
    EXPECT_TRUE(widget.CurrentStyleAndLayoutStartTime().is_null());
    widget.BeginMainFrame(nested_args);
    widget.UpdateLifecycle(WebLifecycleUpdate::kAll,
                           DocumentUpdateReason::kTest);
    EXPECT_EQ(widget.RecordRenderingUpdateEndTime(base::TimeTicks::Now()),
              nullptr);
    static_cast<WidgetBaseClient&>(widget).DidBeginMainFrame();
  }

  EXPECT_TRUE(widget.CurrentStyleAndLayoutStartTime().is_null());
  EXPECT_EQ(widget.LastBeginMainFrameSourceId(), outer_args.frame_id.source_id);

  const base::TimeTicks end_time = base::TimeTicks::Now();
  AnimationFrameTimingInfo* info =
      widget.RecordRenderingUpdateEndTime(end_time);

  ASSERT_NE(info, nullptr);
  EXPECT_EQ(info->FrameStartTime(), t0);
  EXPECT_EQ(info->BeginFrameId(), outer_args.frame_id);
  EXPECT_GE(info->RenderStartTime(), before_outer_bmf);
  EXPECT_LE(info->RenderStartTime(), after_outer_bmf);
  EXPECT_TRUE(info->StyleAndLayoutStartTime().is_null());
  EXPECT_EQ(info->RenderEndTime(), end_time);
  EXPECT_THAT(info->TaskIntervals(), testing::Contains(TimingInterval(t0, t1)));

  static_cast<WidgetBaseClient&>(widget).DidBeginMainFrame();
  EXPECT_TRUE(widget.CurrentStyleAndLayoutStartTime().is_null());
}

TEST_F(AnimationFrameTimingMonitorTest,
       DidBeginMainFrameWithoutPaintReturnsToPendingFrame) {
  LoadEmptyDocument();

  LocalFrame* frame = MainFrame().GetFrame();
  LocalDOMWindow& window = *frame->DomWindow();
  ScopedMonitor monitor;

  const base::TimeTicks t0 = base::TimeTicks::Now() - base::Milliseconds(200);
  const base::TimeTicks t1 = t0 + base::Milliseconds(60);
  monitor->WillProcessTask(t0);
  monitor->OnMainThreadTaskCompleted(t0, t1, frame);

  const viz::BeginFrameId aborted_frame_id(/*source_id=*/1,
                                           /*sequence_number=*/10);
  const viz::BeginFrameId final_frame_id(/*source_id=*/1,
                                         /*sequence_number=*/11);

  // BeginMainFrame finishes via DidBeginMainFrame without reaching paint.
  const base::TimeTicks aborted_task_start = base::TimeTicks::Now();
  monitor->WillProcessTask(aborted_task_start);
  monitor->BeginMainFrame(window, aborted_frame_id, aborted_task_start);
  monitor->DidBeginMainFrame();
  monitor->OnMainThreadTaskCompleted(aborted_task_start, aborted_task_start,
                                     /*frame=*/nullptr);

  // Stray non-BeginMainFrame lifecycle work must now be ignored.
  monitor->WillPerformStyleAndLayoutCalculation(base::TimeTicks::Now());
  EXPECT_EQ(
      monitor->RecordRenderingUpdateEndTime(window, base::TimeTicks::Now()),
      nullptr);

  // Subsequent frame-related task duration must still accumulate because the
  // monitor returned to kPendingFrame (rather than kIdle or kRenderingFrame).
  const base::TimeTicks t2 = t1 + base::Milliseconds(10);
  const base::TimeTicks t3 = t2 + base::Milliseconds(80);
  monitor->WillProcessTask(t2);
  monitor->OnMainThreadTaskCompleted(t2, t3, frame);

  const base::TimeTicks final_bmf_start = base::TimeTicks::Now();
  monitor->WillProcessTask(final_bmf_start);
  monitor->BeginMainFrame(window, final_frame_id, final_bmf_start);
  const base::TimeTicks end_time = base::TimeTicks::Now();
  AnimationFrameTimingInfo* info =
      monitor->RecordRenderingUpdateEndTime(window, end_time);

  ASSERT_NE(info, nullptr);
  EXPECT_EQ(info->FrameStartTime(), t0);
  EXPECT_EQ(info->BeginFrameId(), final_frame_id);
  EXPECT_EQ(info->RenderStartTime(), final_bmf_start);
  EXPECT_TRUE(info->StyleAndLayoutStartTime().is_null());
  EXPECT_EQ(info->RenderEndTime(), end_time);
  EXPECT_THAT(info->TaskIntervals(), testing::Contains(TimingInterval(t0, t1)));
  EXPECT_THAT(info->TaskIntervals(), testing::Contains(TimingInterval(t2, t3)));
}

TEST_F(AnimationFrameTimingMonitorTest,
       WebFrameWidgetNestedBeginMainFrameAndSyncPaintIgnored) {
  LoadEmptyDocument();

  viz::BeginFrameArgs outer_args;
  outer_args.frame_id = viz::BeginFrameId(/*source_id=*/1,
                                          /*sequence_number=*/10);
  outer_args.frame_time = base::TimeTicks::Now();

  viz::BeginFrameArgs nested_args;
  nested_args.frame_id = viz::BeginFrameId(/*source_id=*/2,
                                           /*sequence_number=*/20);
  nested_args.frame_time = outer_args.frame_time;

  bool nested_callback_ran = false;
  GetDocument().GetScriptedAnimationController().EnqueueTask(blink::BindOnce(
      [](WebFrameWidgetImpl* widget, const viz::BeginFrameArgs& nested_args,
         bool* ran) {
        *ran = true;
        // Re-entrant rendering calls during BeginMainFrame's animate step
        // (without context pause) must all be ignored by LoAF tracking.
        // Calling BeginMainFrame first also confirms its AutoReset restores
        // in_begin_main_frame_ to true for the subsequent calls.
        widget->BeginMainFrame(nested_args);
        EXPECT_TRUE(widget->CurrentStyleAndLayoutStartTime().is_null());
        widget->UpdateLifecycle(WebLifecycleUpdate::kAll,
                                DocumentUpdateReason::kTest);
        EXPECT_EQ(widget->RecordRenderingUpdateEndTime(base::TimeTicks::Now() +
                                                       base::Milliseconds(60)),
                  nullptr);
        static_cast<WidgetBaseClient*>(widget)->DidBeginMainFrame();
      },
      WrapPersistent(&GetWebFrameWidget()), nested_args,
      blink::Unretained(&nested_callback_ran)));

  GetWebFrameWidget().BeginMainFrame(outer_args);
  ASSERT_TRUE(nested_callback_ran);
  EXPECT_TRUE(GetWebFrameWidget().CurrentStyleAndLayoutStartTime().is_null());
  EXPECT_EQ(GetWebFrameWidget().LastBeginMainFrameSourceId(),
            outer_args.frame_id.source_id);

  const base::TimeTicks end_time =
      base::TimeTicks::Now() + base::Milliseconds(60);
  AnimationFrameTimingInfo* info =
      GetWebFrameWidget().RecordRenderingUpdateEndTime(end_time);

  ASSERT_NE(info, nullptr);
  EXPECT_EQ(info->BeginFrameId(), outer_args.frame_id);
  EXPECT_TRUE(info->StyleAndLayoutStartTime().is_null());
  EXPECT_EQ(info->RenderEndTime(), end_time);

  static_cast<WidgetBaseClient&>(GetWebFrameWidget()).DidBeginMainFrame();
  EXPECT_TRUE(GetWebFrameWidget().CurrentStyleAndLayoutStartTime().is_null());
}

}  // namespace blink
