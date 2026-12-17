// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/window_performance.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "base/json/json_reader.h"
#include "base/test/tracing/trace_event_analyzer.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/time/time.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_performance_observer_callback.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_performance_observer_init.h"
#include "third_party/blink/renderer/core/dom/document_init.h"
#include "third_party/blink/renderer/core/execution_context/security_context_init.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/performance_monitor.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/loader/document_load_timing.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/performance_entry_names.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/mock_policy_container_host.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance_container_timing.h"
#include "third_party/blink/renderer/core/timing/performance_element_timing.h"
#include "third_party/blink/renderer/core/timing/performance_observer.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

class WindowPerformanceTest : public testing::Test {
 protected:
  void SetUp() override {
    // We don't want the perf timeline time origin to start at 0.
    FastForwardBy(base::Seconds(500));
    origin_ = base::TimeTicks::Now();
    ResetPerformance();
  }

  base::TimeTicks GetTimeOrigin() { return origin_; }

  void FastForwardBy(base::TimeDelta delta) {
    CHECK_GE(delta, base::TimeDelta());
    task_environment_.FastForwardBy(delta);
  }

  void AddLongTaskObserver() {
    // simulate with filter options.
    performance_->observer_filter_options_ |= PerformanceEntry::kLongTask;
  }

  void AddLongAnimationFrameEntry(PerformanceEntry* entry) {
    performance_->AddLongAnimationFrameEntry(entry);
  }

  LocalFrame* GetFrame() const { return &page_holder_->GetFrame(); }

  LocalDOMWindow* GetWindow() const { return GetFrame()->DomWindow(); }

  String SanitizedAttribution(ExecutionContext* context,
                              bool has_multiple_contexts,
                              LocalFrame* observer_frame) {
    return WindowPerformance::SanitizedAttribution(
               context, has_multiple_contexts, observer_frame)
        .first;
  }

  void ResetPerformance() {
    page_holder_ = nullptr;
    page_holder_ = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
    page_holder_->GetDocument().SetURL(KURL("https://example.com"));

    LocalDOMWindow* window = LocalDOMWindow::From(GetScriptState());
    performance_ = DOMWindowPerformance::performance(*window);
    performance_->ResetTimeOriginForTesting(GetTimeOrigin());
  }

  ScriptState* GetScriptState() const {
    return ToScriptStateForMainWorld(page_holder_->GetDocument().GetFrame());
  }

  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::TracingEnvironment tracing_environment_;
  Persistent<WindowPerformance> performance_;
  std::unique_ptr<DummyPageHolder> page_holder_;
  base::TimeTicks origin_;
};

TEST_F(WindowPerformanceTest, SanitizedLongTaskName) {
  // Unable to attribute, when no execution contents are available.
  EXPECT_EQ("unknown", SanitizedAttribution(nullptr, false, GetFrame()));

  // Attribute for same context (and same origin).
  EXPECT_EQ("self", SanitizedAttribution(GetWindow(), false, GetFrame()));

  // Unable to attribute, when multiple script execution contents are involved.
  EXPECT_EQ("multiple-contexts",
            SanitizedAttribution(GetWindow(), true, GetFrame()));
}

TEST_F(WindowPerformanceTest, SanitizedLongTaskName_CrossOrigin) {
  // Create another dummy page holder and pretend it is an iframe.
  DummyPageHolder another_page(gfx::Size(400, 300));
  another_page.GetDocument().SetURL(KURL("https://iframed.com/bar"));

  // Unable to attribute, when no execution contents are available.
  EXPECT_EQ("unknown", SanitizedAttribution(nullptr, false, GetFrame()));

  // Attribute for same context (and same origin).
  EXPECT_EQ("cross-origin-unreachable",
            SanitizedAttribution(another_page.GetFrame().DomWindow(), false,
                                 GetFrame()));
}

// https://crbug.com/706798: Checks that after navigation that have replaced the
// window object, calls to not garbage collected yet WindowPerformance belonging
// to the old window do not cause a crash.
TEST_F(WindowPerformanceTest, NavigateAway) {
  AddLongTaskObserver();

  // Simulate navigation commit.
  GetFrame()->DomWindow()->FrameDestroyed();
}

// Checks that WindowPerformance object and its fields (like PerformanceTiming)
// function correctly after transition to another document in the same window.
// This happens when a page opens a new window and it navigates to a same-origin
// document.
TEST(PerformanceLifetimeTest, SurviveContextSwitch) {
  test::TaskEnvironment task_environment;
  auto page_holder = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  // Emulate a new window inheriting the origin for its initial empty document
  // from its opener. This is necessary to ensure window reuse below, as that
  // only happens when origins match.
  KURL url("http://example.com");
  page_holder->GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(SecurityOrigin::Create(KURL(url)));

  WindowPerformance* perf =
      DOMWindowPerformance::performance(*page_holder->GetFrame().DomWindow());
  PerformanceTiming* timing = perf->timing();
  PerformanceTimelineEntryIdInfo navigation_id = perf->NavigationId();

  auto* document_loader = page_holder->GetFrame().Loader().GetDocumentLoader();
  ASSERT_TRUE(document_loader);
  document_loader->GetTiming().SetNavigationStart(base::TimeTicks::Now());

  EXPECT_EQ(page_holder->GetFrame().DomWindow(), perf->DomWindow());
  EXPECT_EQ(page_holder->GetFrame().DomWindow(), timing->DomWindow());
  auto navigation_start = timing->navigationStart();
  EXPECT_NE(0U, navigation_start);

  // Simulate changing the document while keeping the window.
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
  MockPolicyContainerHost mock_policy_container_host;
  params->policy_container = std::make_unique<WebPolicyContainer>(
      WebPolicyContainerPolicies(),
      mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
  page_holder->GetFrame().Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(perf, DOMWindowPerformance::performance(
                      *page_holder->GetFrame().DomWindow()));
  EXPECT_EQ(navigation_id, perf->NavigationId());
  EXPECT_EQ(timing, perf->timing());
  EXPECT_EQ(page_holder->GetFrame().DomWindow(), perf->DomWindow());
  EXPECT_EQ(page_holder->GetFrame().DomWindow(), timing->DomWindow());
  EXPECT_LE(navigation_start, timing->navigationStart());
}

// Make sure the output entries with the same timestamps follow the insertion
// order. (http://crbug.com/767560)
TEST_F(WindowPerformanceTest, EnsureEntryListOrder) {
  // Need to have an active V8 context for ScriptValues to operate.
  v8::HandleScope handle_scope(GetScriptState()->GetIsolate());
  v8::Local<v8::Context> context = GetScriptState()->GetContext();
  v8::Context::Scope context_scope(context);

  DummyExceptionStateForTesting exception_state;
  FastForwardBy(base::Seconds(2));
  for (int i = 0; i < 8; i++) {
    performance_->mark(GetScriptState(), AtomicString::Number(i), nullptr,
                       exception_state);
  }
  FastForwardBy(base::Seconds(2));
  for (int i = 8; i < 17; i++) {
    performance_->mark(GetScriptState(), AtomicString::Number(i), nullptr,
                       exception_state);
  }

  PerformanceEntryVector entries =
      performance_->getEntriesByType(performance_entry_names::kMark);
  EXPECT_EQ(17U, entries.size());
  for (int i = 0; i < 8; i++) {
    EXPECT_EQ(AtomicString::Number(i), entries[i]->name());
    EXPECT_EQ(2000, entries[i]->startTime());
  }
  for (int i = 8; i < 17; i++) {
    EXPECT_EQ(AtomicString::Number(i), entries[i]->name());
    EXPECT_EQ(4000, entries[i]->startTime());
  }
}

// The trace_analyzer does not work on platforms on which the migration of
// tracing into Perfetto has not completed.
TEST_F(WindowPerformanceTest, PerformanceMarkTraceEvent) {
  v8::HandleScope handle_scope(GetScriptState()->GetIsolate());
  v8::Local<v8::Context> context = GetScriptState()->GetContext();
  v8::Context::Scope context_scope(context);
  DummyExceptionStateForTesting exception_state;

  using trace_analyzer::Query;
  trace_analyzer::Start("*");

  performance_->mark(GetScriptState(), AtomicString("test_trace"), nullptr,
                     exception_state);

  auto analyzer = trace_analyzer::Stop();

  trace_analyzer::TraceEventVector events;

  Query q = Query::EventNameIs("test_trace");
  analyzer->FindEvents(q, &events);
  EXPECT_EQ(1u, events.size());

  EXPECT_EQ("blink.user_timing", events[0]->category);

  ASSERT_TRUE(events[0]->HasDictArg("data"));

  base::DictValue arg_dict = events[0]->GetKnownArgAsDict("data");

  std::optional<double> start_time = arg_dict.FindDouble("startTime");
  ASSERT_TRUE(start_time.has_value());

  // The navigationId should be recorded if performance.mark is executed by a
  // document.
  ASSERT_NE(arg_dict.FindStr("navigationId"), std::nullopt);
}

TEST_F(WindowPerformanceTest, ElementTimingTraceEvent) {
  using trace_analyzer::Query;
  trace_analyzer::Start("*");
  // |element| needs to be non-null to prevent a crash.
  PerformanceElementTiming* entry = PerformanceElementTiming::Create(
      AtomicString("image-paint"), "url", gfx::RectF(10, 20, 30, 40),
      /*load_time=*/1000, AtomicString("identifier"), 200, 300,
      AtomicString("id"),
      /*element=*/page_holder_->GetDocument().documentElement(),
      performance_->DomWindow());
  entry->FinalizeEntry(DOMPaintTimingInfo{2000, 2000},
                       performance_->NavigationId().web_exposed_id);
  performance_->AddElementTiming(entry);
  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  Query q = Query::EventNameIs("PerformanceElementTiming");
  analyzer->FindEvents(q, &events);
  EXPECT_EQ(1u, events.size());
  EXPECT_EQ("loading", events[0]->category);
  EXPECT_TRUE(events[0]->HasStringArg("frame"));

  ASSERT_TRUE(events[0]->HasDictArg("data"));
  base::DictValue arg_dict = events[0]->GetKnownArgAsDict("data");
  EXPECT_EQ(arg_dict.FindStr("elementType"), "image-paint");
  EXPECT_EQ(arg_dict.FindInt("loadTime").value_or(-1), 1000);
  EXPECT_EQ(arg_dict.FindInt("renderTime").value_or(-1), 2000);
  EXPECT_EQ(arg_dict.FindDouble("rectLeft").value_or(-1), 10);
  EXPECT_EQ(arg_dict.FindDouble("rectTop").value_or(-1), 20);
  EXPECT_EQ(arg_dict.FindDouble("rectWidth").value_or(-1), 30);
  EXPECT_EQ(arg_dict.FindDouble("rectHeight").value_or(-1), 40);
  EXPECT_EQ(arg_dict.FindStr("identifier"), "identifier");
  EXPECT_EQ(arg_dict.FindInt("naturalWidth").value_or(-1), 200);
  EXPECT_EQ(arg_dict.FindInt("naturalHeight").value_or(-1), 300);
  EXPECT_EQ(arg_dict.FindStr("elementId"), "id");
  EXPECT_EQ(arg_dict.FindStr("url"), "url");
  ASSERT_TRUE(arg_dict.FindInt("nodeId").has_value());
}

TEST_F(WindowPerformanceTest, ContainerTimingTraceEvent) {
  using trace_analyzer::Query;
  trace_analyzer::Start("*");
  PerformanceContainerTiming* entry = PerformanceContainerTiming::Create(
      gfx::Rect(10, 20, 30, 40), 1200, /*root_element=*/nullptr,
      AtomicString("identifier"), /*last_painted_element=*/nullptr,
      performance_->DomWindow());
  entry->FinalizeEntry(DOMPaintTimingInfo{2000, 2000},
                       performance_->NavigationId().web_exposed_id,
                       /*first_render_time=*/1000);
  performance_->AddContainerTiming(entry);
  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  Query q = Query::EventNameIs("PerformanceContainerTiming");
  analyzer->FindEvents(q, &events);
  EXPECT_EQ(1u, events.size());
  EXPECT_EQ("loading", events[0]->category);
  EXPECT_TRUE(events[0]->HasStringArg("frame"));

  ASSERT_TRUE(events[0]->HasDictArg("data"));
  base::DictValue arg_dict = events[0]->GetKnownArgAsDict("data");
  EXPECT_EQ(arg_dict.FindStr("elementType"), "");
  EXPECT_EQ(arg_dict.FindInt("startTime").value_or(-1), 2000);
  EXPECT_EQ(arg_dict.FindInt("firstRenderTime").value_or(-1), 1000);
  EXPECT_EQ(arg_dict.FindInt("duration").value_or(-1), 0);
  EXPECT_EQ(arg_dict.FindDouble("rectLeft").value_or(-1), 10);
  EXPECT_EQ(arg_dict.FindDouble("rectTop").value_or(-1), 20);
  EXPECT_EQ(arg_dict.FindDouble("rectWidth").value_or(-1), 30);
  EXPECT_EQ(arg_dict.FindDouble("rectHeight").value_or(-1), 40);
  EXPECT_EQ(arg_dict.FindDouble("size").value_or(-1), 1200);
  EXPECT_EQ(arg_dict.FindStr("identifier"), "identifier");
}

TEST_F(WindowPerformanceTest, ContainerTimingDroppedEntriesCount) {
  // Matches kDefaultContainerTimingBufferSize in performance.cc.
  constexpr wtf_size_t kBufferSize = 150;
  for (wtf_size_t i = 0; i <= kBufferSize; ++i) {
    PerformanceContainerTiming* entry = PerformanceContainerTiming::Create(
        gfx::Rect(10, 20, 30, 40), 1200, /*root_element=*/nullptr,
        AtomicString("identifier"), /*last_painted_element=*/nullptr,
        performance_->DomWindow());
    entry->FinalizeEntry(DOMPaintTimingInfo{2000, 2000},
                         performance_->NavigationId().web_exposed_id,
                         /*first_render_time=*/1000);
    performance_->AddContainerTiming(entry);
  }
  EXPECT_EQ(
      kBufferSize,
      performance_->getBufferedEntriesByType(AtomicString("container")).size());
  EXPECT_EQ(1, performance_->GetDroppedEntriesForTypesForTesting(
                   PerformanceEntry::kContainer));
}

TEST_F(WindowPerformanceTest, LongAnimationFrameUseCounters) {
  class DummyLongAnimationFrameEntry final : public PerformanceEntry {
   public:
    explicit DummyLongAnimationFrameEntry(DOMWindow* source)
        : PerformanceEntry(/*duration=*/100.0,
                           performance_entry_names::kLongAnimationFrame,
                           /*start_time=*/0.0,
                           source,
                           /*navigation_id=*/1) {}
    const AtomicString& entryType() const override {
      return performance_entry_names::kLongAnimationFrame;
    }
    PerformanceEntryType EntryTypeEnum() const override {
      return PerformanceEntry::kLongAnimationFrame;
    }
  };

  Document& document = page_holder_->GetDocument();
  EXPECT_FALSE(
      document.IsUseCounted(WebFeature::kLongAnimationFrameEntryEmitted));
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kLongAnimationFrameExplicitlyRequested));
  EXPECT_FALSE(document.IsUseCounted(WebFeature::kLongAnimationFrameObserved));

  // Emit a LoAF entry before any observer is registered: only EntryEmitted
  // is counted.
  AddLongAnimationFrameEntry(
      MakeGarbageCollected<DummyLongAnimationFrameEntry>(GetWindow()));
  EXPECT_TRUE(
      document.IsUseCounted(WebFeature::kLongAnimationFrameEntryEmitted));
  EXPECT_FALSE(document.IsUseCounted(
      WebFeature::kLongAnimationFrameExplicitlyRequested));
  EXPECT_FALSE(document.IsUseCounted(WebFeature::kLongAnimationFrameObserved));

  // Observe without buffered:true: ExplicitlyRequested is counted, Observed
  // remains false.
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  v8::Local<v8::Function> callback =
      v8::Function::New(script_state->GetContext(), nullptr).ToLocalChecked();
  auto* observer = MakeGarbageCollected<PerformanceObserver>(
      GetWindow(), performance_,
      V8PerformanceObserverCallback::Create(callback));
  PerformanceObserverInit* options = PerformanceObserverInit::Create();
  options->setType("long-animation-frame");
  options->setBuffered(false);
  NonThrowableExceptionState exception_state;
  observer->observe(script_state, options, exception_state);

  EXPECT_TRUE(document.IsUseCounted(
      WebFeature::kLongAnimationFrameExplicitlyRequested));
  EXPECT_FALSE(document.IsUseCounted(WebFeature::kLongAnimationFrameObserved));

  // Observe with buffered:true: the buffered LoAF entry is enqueued and
  // triggers Observed.
  options->setBuffered(true);
  observer->observe(script_state, options, exception_state);
  EXPECT_TRUE(document.IsUseCounted(WebFeature::kLongAnimationFrameObserved));

  // Clear Observed and emit a live LoAF entry to verify live notification also
  // triggers Observed.
  document.ClearUseCounterForTesting(WebFeature::kLongAnimationFrameObserved);
  AddLongAnimationFrameEntry(
      MakeGarbageCollected<DummyLongAnimationFrameEntry>(GetWindow()));
  EXPECT_TRUE(document.IsUseCounted(WebFeature::kLongAnimationFrameObserved));
}

class WindowPerformanceNavigationIdTest : public testing::Test {
 protected:
  test::TaskEnvironment task_environment_;
};

TEST_F(WindowPerformanceNavigationIdTest, NavigationIdHardNavigations) {
  // Initial navigation: randomly generated IDs, assumed to be hard nav.
  std::vector<uint64_t> ids;
  for (int i = 0; i < 100; ++i) {
    // Making a new scope is like a hard nav (the ID gets generated via the
    // constructor of LocalDOMWindow).
    V8TestingScope scope;
    const WindowPerformance* performance =
        DOMWindowPerformance::performance(*scope.GetFrame().DomWindow());
    ASSERT_TRUE(performance);
    EXPECT_EQ(performance->NavigationId().non_web_exposed_id, 1u);
    ids.push_back(performance->NavigationId().web_exposed_id);
  }
  // The IDs are not in sorted order.
  std::vector<uint64_t> sorted_ids(ids.begin(), ids.end());
  std::sort(sorted_ids.begin(), sorted_ids.end());
  EXPECT_NE(sorted_ids, ids);

  // We allow 10 collisions, since the IDs are randomly generated between 100
  // and 10000.
  std::sort(ids.begin(), ids.end());
  auto last = std::unique(ids.begin(), ids.end());
  auto num_collisions = std::distance(last, ids.end());
  EXPECT_LT(num_collisions, 10u);
  ids.erase(last, ids.end());
}

TEST_F(WindowPerformanceNavigationIdTest, NavigationIdSoftNavigations) {
  // Initial navigation: randomly generated ID, assumed to be hard nav.
  V8TestingScope scope;
  WindowPerformance* performance =
      DOMWindowPerformance::performance(*scope.GetFrame().DomWindow());
  EXPECT_EQ(performance->NavigationId().non_web_exposed_id, 1u);
  uint64_t navigation_id1 = performance->NavigationId().web_exposed_id;

  // Soft navigation or back-forward cache restoration: incremented ID.
  performance->IncrementNavigationId();
  EXPECT_EQ(performance->NavigationId().non_web_exposed_id, 2u);
  uint64_t navigation_id3 = performance->NavigationId().web_exposed_id;
  EXPECT_NE(navigation_id1, navigation_id3);
  EXPECT_LT(navigation_id1, navigation_id3);
}

class WindowPerformanceSimTest : public SimTest {
 protected:
  base::DictValue GetFirstAttributionDict(LocalDOMWindow* window,
                                          const PerformanceEntry* entry) {
    ScriptState* script_state = ToScriptStateForMainWorld(window->GetFrame());
    ScriptState::Scope scope(script_state);
    v8::Isolate* isolate = script_state->GetIsolate();
    v8::HandleScope handle_scope(isolate);
    v8::MicrotasksScope microtasks_scope(
        isolate, script_state->GetContext()->GetMicrotaskQueue(),
        v8::MicrotasksScope::kDoNotRunMicrotasks);
    const ScriptObject json_object = entry->toJSONForBinding(script_state);
    const String json_string = ToBlinkString<String>(
        isolate,
        v8::JSON::Stringify(script_state->GetContext(), json_object.V8Object())
            .ToLocalChecked(),
        kDoNotExternalize);
    std::optional<base::DictValue> parsed = base::JSONReader::ReadDict(
        json_string.Utf8(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    CHECK(parsed.has_value());
    const base::ListValue* attribution_list = parsed->FindList("attribution");
    CHECK(attribution_list);
    CHECK_EQ(1u, attribution_list->size());
    CHECK((*attribution_list)[0].is_dict());
    return (*attribution_list)[0].GetDict().Clone();
  }

  void ExpectLongTaskAttribution(LocalDOMWindow* observer_window,
                                 const PerformanceEntry* entry,
                                 const char* expected_name,
                                 const char* expected_container_type,
                                 const char* expected_container_id,
                                 const char* expected_container_name,
                                 const char* expected_container_src) {
    EXPECT_EQ(expected_name, entry->name());
    base::DictValue attr = GetFirstAttributionDict(observer_window, entry);
    EXPECT_EQ(expected_container_type, attr.FindStr("containerType"));
    EXPECT_EQ(expected_container_id, attr.FindStr("containerId"));
    EXPECT_EQ(expected_container_name, attr.FindStr("containerName"));
    EXPECT_EQ(expected_container_src, attr.FindStr("containerSrc"));
  }
};

TEST_F(WindowPerformanceSimTest, LongTaskContainerAttributionOriginChecks) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  SimRequest cross_origin_child_resource("https://sub.example.com/child.html",
                                         "text/html");
  SimRequest grandchild_resource("https://example.com/grandchild.html",
                                 "text/html");
  SimRequest cross_grandchild_resource(
      "https://sub.example.com/cross_grandchild.html", "text/html");
  SimRequest same_origin_child_resource(
      "https://example.com/same_origin_child.html", "text/html");

  LoadURL("https://example.com/main.html");
  main_resource.Complete(R"HTML(
    <body>
      <iframe id="cross-child-id"
              name="cross-child-name"
              src="https://sub.example.com/child.html"></iframe>
      <iframe id="same-child-id"
              name="same-child-name"
              src="https://example.com/same_origin_child.html"></iframe>
    </body>
  )HTML");
  cross_origin_child_resource.Complete(R"HTML(
    <body>
      <iframe id="grandchild-id"
              name="grandchild-name"
              src="https://example.com/grandchild.html"></iframe>
      <iframe id="cross-grandchild-id"
              name="cross-grandchild-name"
              src="https://sub.example.com/cross_grandchild.html"></iframe>
    </body>
  )HTML");
  grandchild_resource.Complete("<body></body>");
  cross_grandchild_resource.Complete("<body></body>");
  same_origin_child_resource.Complete("<body></body>");

  auto* cross_iframe = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("cross-child-id")));
  ASSERT_TRUE(cross_iframe);
  Document* cross_child_doc = cross_iframe->contentDocument();
  ASSERT_TRUE(cross_child_doc);

  auto* grandchild_iframe = To<HTMLIFrameElement>(
      cross_child_doc->getElementById(AtomicString("grandchild-id")));
  ASSERT_TRUE(grandchild_iframe);
  Document* grandchild_doc = grandchild_iframe->contentDocument();
  ASSERT_TRUE(grandchild_doc);

  auto* cross_grandchild_iframe = To<HTMLIFrameElement>(
      cross_child_doc->getElementById(AtomicString("cross-grandchild-id")));
  ASSERT_TRUE(cross_grandchild_iframe);
  Document* cross_grandchild_doc = cross_grandchild_iframe->contentDocument();
  ASSERT_TRUE(cross_grandchild_doc);

  auto* same_iframe = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("same-child-id")));
  ASSERT_TRUE(same_iframe);
  Document* same_child_doc = same_iframe->contentDocument();
  ASSERT_TRUE(same_child_doc);

  WindowPerformance* main_perf =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  WindowPerformance* cross_child_perf =
      DOMWindowPerformance::performance(*cross_child_doc->domWindow());
  WindowPerformance* grandchild_perf =
      DOMWindowPerformance::performance(*grandchild_doc->domWindow());
  WindowPerformance* cross_grandchild_perf =
      DOMWindowPerformance::performance(*cross_grandchild_doc->domWindow());
  WindowPerformance* same_child_perf =
      DOMWindowPerformance::performance(*same_child_doc->domWindow());
  ASSERT_TRUE(main_perf);
  ASSERT_TRUE(cross_child_perf);
  ASSERT_TRUE(grandchild_perf);
  ASSERT_TRUE(cross_grandchild_perf);
  ASSERT_TRUE(same_child_perf);

  const base::TimeTicks start_time = base::TimeTicks::Now();
  const base::TimeTicks end_time = start_time + base::Milliseconds(60);

  // 1. Cross-origin child frame observing its own long task ("self"):
  // The container <iframe> belongs to the cross-origin parent document
  // (https://example.com), so container attributes must be withheld.
  cross_child_perf->ReportLongTask(start_time, end_time,
                                   cross_child_doc->domWindow(),
                                   /*has_multiple_contexts=*/false);
  PerformanceEntryVector cross_child_entries =
      cross_child_perf->getBufferedEntriesByType(
          performance_entry_names::kLongtask);
  ASSERT_EQ(1u, cross_child_entries.size());
  ExpectLongTaskAttribution(cross_child_doc->domWindow(),
                            cross_child_entries[0].Get(), "self", "window", "",
                            "", "");

  // 2. Top-level frame observing a long task in a same-origin grandchild frame
  // embedded inside an intermediate cross-origin frame
  // ("same-origin-descendant"):
  // The grandchild's container <iframe> belongs to the cross-origin child
  // document (https://sub.example.com), so container attributes must be
  // withheld.
  main_perf->ReportLongTask(start_time, end_time, grandchild_doc->domWindow(),
                            /*has_multiple_contexts=*/false);
  PerformanceEntryVector main_entries =
      main_perf->getBufferedEntriesByType(performance_entry_names::kLongtask);
  ASSERT_EQ(1u, main_entries.size());
  ExpectLongTaskAttribution(GetDocument().domWindow(), main_entries[0].Get(),
                            "same-origin-descendant", "window", "", "", "");

  // 3. Unrelated same-origin frame observing a long task in a same-origin
  // frame whose embedding parent document is cross-origin ("same-origin"):
  // container attributes must be withheld.
  same_child_perf->ReportLongTask(start_time, end_time,
                                  grandchild_doc->domWindow(),
                                  /*has_multiple_contexts=*/false);
  PerformanceEntryVector same_child_entries =
      same_child_perf->getBufferedEntriesByType(
          performance_entry_names::kLongtask);
  ASSERT_EQ(1u, same_child_entries.size());
  ExpectLongTaskAttribution(same_child_doc->domWindow(),
                            same_child_entries[0].Get(), "same-origin",
                            "window", "", "", "");

  // 4. Descendant frame observing a long task in a same-origin ancestor whose
  // embedding parent document is cross-origin ("same-origin-ancestor"):
  // cross_grandchild (https://sub.example.com) observes cross_child
  // (https://sub.example.com), whose container <iframe> lives in main_doc
  // (https://example.com), so container attributes must be withheld.
  cross_grandchild_perf->ReportLongTask(start_time, end_time,
                                        cross_child_doc->domWindow(),
                                        /*has_multiple_contexts=*/false);
  PerformanceEntryVector cross_grandchild_entries =
      cross_grandchild_perf->getBufferedEntriesByType(
          performance_entry_names::kLongtask);
  ASSERT_EQ(1u, cross_grandchild_entries.size());
  ExpectLongTaskAttribution(cross_grandchild_doc->domWindow(),
                            cross_grandchild_entries[0].Get(),
                            "same-origin-ancestor", "window", "", "", "");

  // 5. Positive controls: When the embedding parent document is same-origin
  // with the observing frame ("self", "same-origin-descendant", "same-origin",
  // and "cross-origin-descendant"), container attributes are populated.
  same_child_perf->ReportLongTask(start_time + base::Milliseconds(100),
                                  end_time + base::Milliseconds(100),
                                  same_child_doc->domWindow(),
                                  /*has_multiple_contexts=*/false);
  same_child_entries = same_child_perf->getBufferedEntriesByType(
      performance_entry_names::kLongtask);
  ASSERT_EQ(2u, same_child_entries.size());
  ExpectLongTaskAttribution(same_child_doc->domWindow(),
                            same_child_entries[1].Get(), "self", "iframe",
                            "same-child-id", "same-child-name",
                            "https://example.com/same_origin_child.html");

  main_perf->ReportLongTask(start_time + base::Milliseconds(100),
                            end_time + base::Milliseconds(100),
                            same_child_doc->domWindow(),
                            /*has_multiple_contexts=*/false);
  main_entries =
      main_perf->getBufferedEntriesByType(performance_entry_names::kLongtask);
  ASSERT_EQ(2u, main_entries.size());
  ExpectLongTaskAttribution(GetDocument().domWindow(), main_entries[1].Get(),
                            "same-origin-descendant", "iframe", "same-child-id",
                            "same-child-name",
                            "https://example.com/same_origin_child.html");

  grandchild_perf->ReportLongTask(start_time + base::Milliseconds(100),
                                  end_time + base::Milliseconds(100),
                                  same_child_doc->domWindow(),
                                  /*has_multiple_contexts=*/false);
  PerformanceEntryVector grandchild_entries =
      grandchild_perf->getBufferedEntriesByType(
          performance_entry_names::kLongtask);
  ASSERT_EQ(1u, grandchild_entries.size());
  ExpectLongTaskAttribution(grandchild_doc->domWindow(),
                            grandchild_entries[0].Get(), "same-origin",
                            "iframe", "same-child-id", "same-child-name",
                            "https://example.com/same_origin_child.html");

  main_perf->ReportLongTask(start_time + base::Milliseconds(200),
                            end_time + base::Milliseconds(200),
                            cross_child_doc->domWindow(),
                            /*has_multiple_contexts=*/false);
  main_entries =
      main_perf->getBufferedEntriesByType(performance_entry_names::kLongtask);
  ASSERT_EQ(3u, main_entries.size());
  ExpectLongTaskAttribution(GetDocument().domWindow(), main_entries[2].Get(),
                            "cross-origin-descendant", "iframe",
                            "cross-child-id", "cross-child-name",
                            "https://sub.example.com/child.html");
}
}  // namespace blink
