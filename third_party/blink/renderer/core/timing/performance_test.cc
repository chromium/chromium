// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/performance.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/network/public/mojom/load_timing_info.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/back_forward_cache_not_restored_reasons.mojom-blink.h"
#include "third_party/blink/public/mojom/confidence_level.mojom-blink.h"
#include "third_party/blink/public/mojom/navigation/was_activated_option.mojom-blink.h"
#include "third_party/blink/public/mojom/page/page.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/declarative_performance_observer.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/performance_navigation_timing.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/web_policy_container.h"
#include "third_party/blink/public/web/web_navigation_params.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_performance_observer_callback.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_performance_observer_init.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_timing.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/loader/document_load_timing.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/page/frame_tree.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/performance_entry_names.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/mock_policy_container_host.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/timing/back_forward_cache_restoration.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/core/timing/performance_long_task_timing.h"
#include "third_party/blink/renderer/core/timing/performance_observer.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {
namespace {
constexpr int kTimeOrigin = 1;
constexpr int kEvent1Time = 123;
constexpr int kEvent1PageshowStart = 456;
constexpr int kEvent1PageshowEnd = 789;
constexpr int kEvent2Time = 321;
constexpr int kEvent2PageshowStart = 654;
constexpr int kEvent2PageshowEnd = 987;
}  // namespace

class LocalDOMWindow;

class TestPerformance : public Performance {
 public:
  explicit TestPerformance(ScriptState* script_state)
      : Performance(base::TimeTicks() + base::Milliseconds(kTimeOrigin),
                    ExecutionContext::From(script_state)
                        ->CrossOriginIsolatedCapability(),
                    ExecutionContext::From(script_state)
                        ->GetTaskRunner(TaskType::kPerformanceTimeline),
                    ExecutionContext::From(script_state)),
        execution_context_(ExecutionContext::From(script_state)) {}
  ~TestPerformance() override = default;

  ExecutionContext* GetExecutionContext() const override {
    return execution_context_.Get();
  }
  uint64_t interactionCount() const override { return 0; }

  int NumActiveObservers() { return active_observers_.size(); }

  int NumObservers() { return observers_.size(); }

  bool HasPerformanceObserverFor(PerformanceEntry::EntryType entry_type) {
    return HasObserverFor(entry_type);
  }

  using Performance::NotifyObserversOfEntry;

  base::TimeTicks MsAfterTimeOrigin(uint32_t ms) {
    LocalDOMWindow* window = DynamicTo<LocalDOMWindow>(GetExecutionContext());
    DocumentLoader* loader = window->GetFrame()->Loader().GetDocumentLoader();
    return loader->GetTiming().ReferenceMonotonicTime() +
           base::Milliseconds(ms);
  }

  void Trace(Visitor* visitor) const override {
    Performance::Trace(visitor);
    visitor->Trace(execution_context_);
  }

 private:
  Member<ExecutionContext> execution_context_;
};

class PerformanceTest : public PageTestBase {
 public:
  PerformanceTest()
      : PageTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  ~PerformanceTest() override { execution_context_->NotifyContextDestroyed(); }

  void Initialize(ScriptState* script_state) {
    v8::Local<v8::Function> callback =
        v8::Function::New(script_state->GetContext(), nullptr).ToLocalChecked();
    base_ = MakeGarbageCollected<TestPerformance>(script_state);
    cb_ = V8PerformanceObserverCallback::Create(callback);
    observer_ = MakeGarbageCollected<PerformanceObserver>(
        ExecutionContext::From(script_state), base_, cb_);
  }

  void SetUp() override {
    PageTestBase::SetUp();
    execution_context_ = MakeGarbageCollected<NullExecutionContext>();
  }

  ExecutionContext* GetExecutionContext() { return execution_context_.Get(); }

  int NumPerformanceEntriesInObserver() {
    return observer_->performance_entries_.size();
  }

  PerformanceEntryVector PerformanceEntriesInObserver() {
    return observer_->performance_entries_;
  }

  void CheckBackForwardCacheRestoration(PerformanceEntryVector entries) {
    // Retain only back forward cache restoration entries. There should be two.
    auto to_remove =
        std::ranges::remove_if(entries, [](const PerformanceEntry* e) {
          return e->entryType() != "back-forward-cache-restoration";
        });
    entries.erase(to_remove.begin(), to_remove.end());
    EXPECT_EQ(2u, entries.size());

    BackForwardCacheRestoration* b1 =
        static_cast<BackForwardCacheRestoration*>(entries[0].Get());
    EXPECT_EQ(kEvent1Time - kTimeOrigin, b1->startTime());
    EXPECT_EQ(kEvent1PageshowStart - kTimeOrigin, b1->pageshowEventStart());
    EXPECT_EQ(kEvent1PageshowEnd - kTimeOrigin, b1->pageshowEventEnd());

    BackForwardCacheRestoration* b2 =
        static_cast<BackForwardCacheRestoration*>(entries[1].Get());
    EXPECT_EQ(kEvent2Time - kTimeOrigin, b2->startTime());
    EXPECT_EQ(kEvent2PageshowStart - kTimeOrigin, b2->pageshowEventStart());
    EXPECT_EQ(kEvent2PageshowEnd - kTimeOrigin, b2->pageshowEventEnd());
  }

  Persistent<TestPerformance> base_;
  Persistent<ExecutionContext> execution_context_;
  Persistent<PerformanceObserver> observer_;
  Persistent<V8PerformanceObserverCallback> cb_;
};

TEST_F(PerformanceTest, Register) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());

  EXPECT_EQ(0, base_->NumObservers());
  EXPECT_EQ(0, base_->NumActiveObservers());

  base_->RegisterPerformanceObserver(*observer_.Get());
  EXPECT_EQ(1, base_->NumObservers());
  EXPECT_EQ(0, base_->NumActiveObservers());

  base_->UnregisterPerformanceObserver(*observer_.Get());
  EXPECT_EQ(0, base_->NumObservers());
  EXPECT_EQ(0, base_->NumActiveObservers());
}

TEST_F(PerformanceTest, Activate) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());

  EXPECT_EQ(0, base_->NumObservers());
  EXPECT_EQ(0, base_->NumActiveObservers());

  base_->RegisterPerformanceObserver(*observer_.Get());
  EXPECT_EQ(1, base_->NumObservers());
  EXPECT_EQ(0, base_->NumActiveObservers());

  base_->ActivateObserver(*observer_.Get());
  EXPECT_EQ(1, base_->NumObservers());
  EXPECT_EQ(1, base_->NumActiveObservers());

  base_->UnregisterPerformanceObserver(*observer_.Get());
  EXPECT_EQ(0, base_->NumObservers());
  EXPECT_EQ(1, base_->NumActiveObservers());
}

TEST_F(PerformanceTest, AddLongTaskTiming) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());

  // Add a long task entry, but no observer registered.
  base_->AddLongTaskTiming(base::TimeTicks() + base::Seconds(1234),
                           base::TimeTicks() + base::Seconds(5678),
                           AtomicString("window"), AtomicString("same-origin"),
                           AtomicString("www.foo.com/bar"), g_empty_atom,
                           g_empty_atom);
  EXPECT_FALSE(base_->HasPerformanceObserverFor(PerformanceEntry::kLongTask));
  EXPECT_EQ(0, NumPerformanceEntriesInObserver());  // has no effect

  // Make an observer for longtask
  NonThrowableExceptionState exception_state;
  PerformanceObserverInit* options = PerformanceObserverInit::Create();
  Vector<String> entry_type_vec;
  entry_type_vec.push_back("longtask");
  options->setEntryTypes(entry_type_vec);
  observer_->observe(scope.GetScriptState(), options, exception_state);

  EXPECT_TRUE(base_->HasPerformanceObserverFor(PerformanceEntry::kLongTask));
  // Add a long task entry
  base_->AddLongTaskTiming(base::TimeTicks() + base::Seconds(1234),
                           base::TimeTicks() + base::Seconds(5678),
                           AtomicString("window"), AtomicString("same-origin"),
                           AtomicString("www.foo.com/bar"), g_empty_atom,
                           g_empty_atom);
  EXPECT_EQ(1, NumPerformanceEntriesInObserver());  // added an entry
}

TEST_F(PerformanceTest, BackForwardCacheRestoration) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());

  NonThrowableExceptionState exception_state;
  PerformanceObserverInit* options = PerformanceObserverInit::Create();

  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationExplicitlyRequested));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationEntryEmitted));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationObserved));

  // Emit an entry before any observer is registered: only EntryEmitted counts.
  base_->AddBackForwardCacheRestoration(
      base::TimeTicks() + base::Milliseconds(kEvent1Time),
      base::TimeTicks() + base::Milliseconds(kEvent1PageshowStart),
      base::TimeTicks() + base::Milliseconds(kEvent1PageshowEnd));

  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationEntryEmitted));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationExplicitlyRequested));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationObserved));

  // Observe without buffered:true: ExplicitlyRequested counts, Observed does
  // not yet.
  options->setType("back-forward-cache-restoration");
  options->setBuffered(false);
  observer_->observe(scope.GetScriptState(), options, exception_state);
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationExplicitlyRequested));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationObserved));

  // Observe with buffered:true: the already-buffered kEvent1 entry is enqueued
  // and triggers Observed.
  options->setBuffered(true);
  observer_->observe(scope.GetScriptState(), options, exception_state);
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationObserved));
  EXPECT_TRUE(base_->HasPerformanceObserverFor(
      PerformanceEntry::kBackForwardCacheRestoration));

  // Clear Observed and emit a live entry to verify live notification also
  // triggers Observed.
  scope.GetDocument().ClearUseCounterForTesting(
      WebFeature::kBackForwardCacheRestorationObserved);
  base_->AddBackForwardCacheRestoration(
      base::TimeTicks() + base::Milliseconds(kEvent2Time),
      base::TimeTicks() + base::Milliseconds(kEvent2PageshowStart),
      base::TimeTicks() + base::Milliseconds(kEvent2PageshowEnd));
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationObserved));

  auto entries = PerformanceEntriesInObserver();
  CheckBackForwardCacheRestoration(entries);

  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationPotentiallyObserved));
  entries = base_->getEntries();
  CheckBackForwardCacheRestoration(entries);
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationPotentiallyObserved));

  scope.GetDocument().ClearUseCounterForTesting(
      WebFeature::kBackForwardCacheRestorationObserved);
  entries = base_->getEntriesByType(
      performance_entry_names::kBackForwardCacheRestoration);
  CheckBackForwardCacheRestoration(entries);
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kBackForwardCacheRestorationObserved));
}

// Validate ordering after insertion into an empty vector.
TEST_F(PerformanceTest, InsertEntryOnEmptyBuffer) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());

  PerformanceEntryVector test_buffer_;

  PerformanceEventTiming::EventTimingReportingInfo info{
      .creation_time = base_->MsAfterTimeOrigin(0),
      .processing_start_time = base_->MsAfterTimeOrigin(0),
      .processing_end_time = base_->MsAfterTimeOrigin(0),
      .fallback_time = base_->MsAfterTimeOrigin(0)};

  auto* window = LocalDOMWindow::From(scope.GetScriptState());
  ASSERT_TRUE(window);
  auto* performance = DOMWindowPerformance::performance(*window);
  ASSERT_TRUE(performance);

  PerformanceEventTiming* test_entry =
      PerformanceEventTiming::Create(AtomicString("event"), info, false, window,
                                     performance->NavigationId().web_exposed_id,
                                     PerformanceTimelineEntryIdInfo::kNone);

  base_->InsertEntryIntoSortedBuffer(test_buffer_, *test_entry);

  PerformanceEntryVector sorted_buffer_;
  sorted_buffer_.push_back(*test_entry);

  EXPECT_EQ(test_buffer_, sorted_buffer_);
}

// Validate ordering after insertion into a non-empty vector.
TEST_F(PerformanceTest, InsertEntryOnExistingBuffer) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());
  auto* window = LocalDOMWindow::From(scope.GetScriptState());
  ASSERT_TRUE(window);
  auto* performance = DOMWindowPerformance::performance(*window);
  ASSERT_TRUE(performance);

  PerformanceEntryVector test_buffer_;

  // Insert 3 entries into the vector.
  for (int i = 0; i < 3; i++) {
    double tmp = 1.0;
    PerformanceEventTiming::EventTimingReportingInfo info{
        .creation_time = base_->MsAfterTimeOrigin(tmp * i),
        .processing_start_time = base_->MsAfterTimeOrigin(0),
        .processing_end_time = base_->MsAfterTimeOrigin(0),
        .fallback_time = base_->MsAfterTimeOrigin(0)};

    PerformanceEventTiming* entry = PerformanceEventTiming::Create(
        AtomicString("event"), info, false, window,
        performance->NavigationId().web_exposed_id,
        PerformanceTimelineEntryIdInfo::kNone);
    test_buffer_.push_back(*entry);
  }

  PerformanceEventTiming::EventTimingReportingInfo info{
      .creation_time = base_->MsAfterTimeOrigin(1),
      .processing_start_time = base_->MsAfterTimeOrigin(0),
      .processing_end_time = base_->MsAfterTimeOrigin(0),
      .fallback_time = base_->MsAfterTimeOrigin(0)};

  PerformanceEventTiming* test_entry =
      PerformanceEventTiming::Create(AtomicString("event"), info, false, window,
                                     performance->NavigationId().web_exposed_id,
                                     PerformanceTimelineEntryIdInfo::kNone);

  // Create copy of the test_buffer_.
  PerformanceEntryVector sorted_buffer_ = test_buffer_;

  base_->InsertEntryIntoSortedBuffer(test_buffer_, *test_entry);

  sorted_buffer_.push_back(*test_entry);
  std::sort(sorted_buffer_.begin(), sorted_buffer_.end(),
            PerformanceEntry::StartTimeCompareLessThan);

  EXPECT_EQ(test_buffer_, sorted_buffer_);
}

// Validate ordering when inserting to the front of a buffer.
TEST_F(PerformanceTest, InsertEntryToFrontOfBuffer) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());
  auto* window = LocalDOMWindow::From(scope.GetScriptState());
  ASSERT_TRUE(window);
  auto* performance = DOMWindowPerformance::performance(*window);
  ASSERT_TRUE(performance);

  PerformanceEntryVector test_buffer_;

  // Insert 3 entries into the vector.
  for (int i = 0; i < 3; i++) {
    double tmp = 1.0;

    PerformanceEventTiming::EventTimingReportingInfo info{
        .creation_time = base_->MsAfterTimeOrigin(tmp * i),
        .processing_start_time = base_->MsAfterTimeOrigin(0),
        .processing_end_time = base_->MsAfterTimeOrigin(0),
        .fallback_time = base_->MsAfterTimeOrigin(0)};

    PerformanceEventTiming* entry = PerformanceEventTiming::Create(
        AtomicString("event"), info, false, window,
        performance->NavigationId().web_exposed_id,
        PerformanceTimelineEntryIdInfo::kNone);
    test_buffer_.push_back(*entry);
  }

  PerformanceEventTiming::EventTimingReportingInfo info{
      .creation_time = base_->MsAfterTimeOrigin(0),
      .processing_start_time = base_->MsAfterTimeOrigin(0),
      .processing_end_time = base_->MsAfterTimeOrigin(0),
      .fallback_time = base_->MsAfterTimeOrigin(0)};

  PerformanceEventTiming* test_entry =
      PerformanceEventTiming::Create(AtomicString("event"), info, false, window,
                                     performance->NavigationId().web_exposed_id,
                                     PerformanceTimelineEntryIdInfo::kNone);

  // Create copy of the test_buffer_.
  PerformanceEntryVector sorted_buffer_ = test_buffer_;

  base_->InsertEntryIntoSortedBuffer(test_buffer_, *test_entry);

  sorted_buffer_.push_back(*test_entry);
  std::sort(sorted_buffer_.begin(), sorted_buffer_.end(),
            PerformanceEntry::StartTimeCompareLessThan);

  EXPECT_EQ(test_buffer_, sorted_buffer_);
}

TEST_F(PerformanceTest, MergePerformanceEntryVectorsTest) {
  V8TestingScope scope;
  Initialize(scope.GetScriptState());
  auto* window = LocalDOMWindow::From(scope.GetScriptState());
  ASSERT_TRUE(window);
  auto* performance = DOMWindowPerformance::performance(*window);
  ASSERT_TRUE(performance);

  PerformanceEntryVector first_vector;
  PerformanceEntryVector second_vector;

  PerformanceEntryVector test_vector;

  for (int i = 0; i < 6; i += 2) {
    double tmp = 1.0;

    PerformanceEventTiming::EventTimingReportingInfo info{
        .creation_time = base_->MsAfterTimeOrigin(tmp * i),
        .processing_start_time = base_->MsAfterTimeOrigin(0),
        .processing_end_time = base_->MsAfterTimeOrigin(0)};

    PerformanceEventTiming* entry = PerformanceEventTiming::Create(
        AtomicString("event"), info, false, window,
        performance->NavigationId().web_exposed_id);
    first_vector.push_back(*entry);
    test_vector.push_back(*entry);
  }

  for (int i = 1; i < 6; i += 2) {
    double tmp = 1.0;

    PerformanceEventTiming::EventTimingReportingInfo info{
        .creation_time = base_->MsAfterTimeOrigin(tmp * i),
        .processing_start_time = base_->MsAfterTimeOrigin(0),
        .processing_end_time = base_->MsAfterTimeOrigin(0)};

    PerformanceEventTiming* entry = PerformanceEventTiming::Create(
        AtomicString("event"), info, false, window,
        performance->NavigationId().web_exposed_id);
    second_vector.push_back(*entry);
    test_vector.push_back(*entry);
  }

  PerformanceEntryVector all_entries;
  all_entries =
      MergePerformanceEntryVectors(all_entries, first_vector, g_null_atom);
  all_entries =
      MergePerformanceEntryVectors(all_entries, second_vector, g_null_atom);

  std::sort(test_vector.begin(), test_vector.end(),
            PerformanceEntry::StartTimeCompareLessThan);

  EXPECT_EQ(all_entries, test_vector);
}

TEST_F(PerformanceTest, DeclarativePerformanceObserverOptimization) {
  ScopedDeclarativePerformanceObserverForTest
      enable_declarative_performance_observer(true);

  V8TestingScope scope;
  Initialize(scope.GetScriptState());

  int bind_count = 0;
  scope.GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::DeclarativePerformanceObserverHost::Name_,
      BindRepeating(
          [](int* count, mojo::ScopedMessagePipeHandle pipe) {
            (*count)++;
            // Drop pipe immediately (simulating non-opt-in page)
          },
          Unretained(&bind_count)));

  // 1. Call performance.mark()
  base_->mark(scope.GetScriptState(), AtomicString("mark_1"), nullptr,
              scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  // Fast-forward to trigger FlushPerformanceEntries and cause the pipe to drop
  FastForwardBy(Performance::kBufferTimerDelay);

  // The binding attempt should have been made once
  EXPECT_EQ(bind_count, 1);

  // 2. Call performance.mark() a second time.
  // Because it was disconnected, it should skip detail conversion & binding,
  // so bind_count should NOT increase!
  base_->mark(scope.GetScriptState(), AtomicString("mark_2"), nullptr,
              scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  FastForwardBy(Performance::kBufferTimerDelay);

  EXPECT_EQ(bind_count, 1);  // Remains 1!

  // Clean up binder
  scope.GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::DeclarativePerformanceObserverHost::Name_, {});
}

TEST_F(PerformanceTest, GetEntriesByTypeUseCounters) {
  ScopedContainerTimingForTest enable_container_timing(true);
  ScopedScrollPerformanceTimingForTest enable_scroll_timing(true);

  for (const auto& counters : PerformanceEntry::GetUseCounters()) {
    const AtomicString& entry_type_str =
        PerformanceEntry::ToEntryTypeString(counters.entry_type);
    SCOPED_TRACE(entry_type_str);
    V8TestingScope scope;
    auto* window = LocalDOMWindow::From(scope.GetScriptState());
    auto* performance = DOMWindowPerformance::performance(*window);

    EXPECT_FALSE(
        scope.GetDocument().IsUseCounted(counters.explicitly_requested));
    EXPECT_FALSE(
        scope.GetDocument().IsUseCounted(counters.potentially_observed));
    EXPECT_FALSE(scope.GetDocument().IsUseCounted(counters.observed));

    performance->getEntriesByType(entry_type_str);

    EXPECT_EQ(scope.GetDocument().IsUseCounted(counters.explicitly_requested),
              PerformanceEntry::IsValidTimelineEntryType(counters.entry_type));
    EXPECT_FALSE(
        scope.GetDocument().IsUseCounted(counters.potentially_observed));
    // Navigation and initial visibility-state entries are emitted when the
    // window is initialized, so getEntriesByType() returns a non-empty list
    // and records *Observed for those two types.
    const bool has_initial_entry =
        counters.entry_type == PerformanceEntry::kNavigation ||
        counters.entry_type == PerformanceEntry::kVisibilityState;
    EXPECT_EQ(scope.GetDocument().IsUseCounted(counters.observed),
              has_initial_entry);
  }
}

TEST_F(PerformanceTest, FourStageTimelineUseCounters) {
  V8TestingScope scope;
  auto* window = LocalDOMWindow::From(scope.GetScriptState());
  auto* performance = DOMWindowPerformance::performance(*window);

  const auto* mark_counters =
      PerformanceEntry::GetUseCountersForType(PerformanceEntry::kMark);
  ASSERT_TRUE(mark_counters);

  EXPECT_FALSE(scope.GetDocument().IsUseCounted(mark_counters->emitted));
  EXPECT_FALSE(
      scope.GetDocument().IsUseCounted(mark_counters->explicitly_requested));
  EXPECT_FALSE(
      scope.GetDocument().IsUseCounted(mark_counters->potentially_observed));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(mark_counters->observed));

  // 1. Emitting a mark records only *EntryEmitted.
  performance->mark(scope.GetScriptState(), AtomicString("test_mark"), nullptr,
                    scope.GetExceptionState());
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(mark_counters->emitted));
  EXPECT_FALSE(
      scope.GetDocument().IsUseCounted(mark_counters->explicitly_requested));
  EXPECT_FALSE(
      scope.GetDocument().IsUseCounted(mark_counters->potentially_observed));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(mark_counters->observed));

  // 2. Unfiltered getEntries() records kPerformanceGetEntriesWithoutType and
  // *PotentiallyObserved, but not kPerformanceGetEntriesWithType,
  // *ExplicitlyRequested, or *Observed.
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kPerformanceGetEntriesWithoutType));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kPerformanceGetEntriesWithType));
  performance->getEntries();
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kPerformanceGetEntriesWithoutType));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(
      WebFeature::kPerformanceGetEntriesWithType));
  EXPECT_TRUE(
      scope.GetDocument().IsUseCounted(mark_counters->potentially_observed));
  EXPECT_FALSE(
      scope.GetDocument().IsUseCounted(mark_counters->explicitly_requested));
  EXPECT_FALSE(scope.GetDocument().IsUseCounted(mark_counters->observed));

  // 3. Explicit getEntriesByType("mark") records
  // kPerformanceGetEntriesWithType, *ExplicitlyRequested, and *Observed (since
  // an entry is present).
  performance->getEntriesByType(performance_entry_names::kMark);
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(
      WebFeature::kPerformanceGetEntriesWithType));
  EXPECT_TRUE(
      scope.GetDocument().IsUseCounted(mark_counters->explicitly_requested));
  EXPECT_TRUE(scope.GetDocument().IsUseCounted(mark_counters->observed));
}

TEST_F(PerformanceTest, EntryEmittedUseCounters) {
  class DummyPerformanceEntry final : public PerformanceEntry {
   public:
    explicit DummyPerformanceEntry(EntryType entry_type)
        : PerformanceEntry(/*duration=*/0.0,
                           g_empty_atom,
                           /*start_time=*/0.0,
                           /*source=*/nullptr,
                           /*navigation_id=*/0),
          entry_type_(entry_type) {}

    const AtomicString& entryType() const override {
      return PerformanceEntry::ToEntryTypeString(entry_type_);
    }
    PerformanceEntryType EntryTypeEnum() const override { return entry_type_; }

   private:
    EntryType entry_type_;
  };

  for (const auto& counters : PerformanceEntry::GetUseCounters()) {
    const AtomicString& entry_type_str =
        PerformanceEntry::ToEntryTypeString(counters.entry_type);
    SCOPED_TRACE(entry_type_str);

    V8TestingScope scope;
    auto* test_performance =
        MakeGarbageCollected<TestPerformance>(scope.GetScriptState());
    // Clear any *EntryEmitted counter recorded during initial window creation
    // (navigation and visibility-state).
    scope.GetDocument().ClearUseCounterForTesting(counters.emitted);

    EXPECT_FALSE(scope.GetDocument().IsUseCounted(counters.emitted));
    EXPECT_FALSE(
        scope.GetDocument().IsUseCounted(counters.explicitly_requested));
    EXPECT_FALSE(
        scope.GetDocument().IsUseCounted(counters.potentially_observed));
    EXPECT_FALSE(scope.GetDocument().IsUseCounted(counters.observed));

    auto* entry =
        MakeGarbageCollected<DummyPerformanceEntry>(counters.entry_type);
    test_performance->NotifyObserversOfEntry(*entry);

    EXPECT_TRUE(scope.GetDocument().IsUseCounted(counters.emitted));
    EXPECT_FALSE(
        scope.GetDocument().IsUseCounted(counters.explicitly_requested));
    EXPECT_FALSE(
        scope.GetDocument().IsUseCounted(counters.potentially_observed));
    EXPECT_FALSE(scope.GetDocument().IsUseCounted(counters.observed));
  }
}

TEST_F(PerformanceTest, CanExposeNodeRequiresMatchingSourceWindow) {
  V8TestingScope main_scope;
  V8TestingScope other_scope;

  LocalDOMWindow* main_window = main_scope.GetFrame().DomWindow();
  LocalDOMWindow* other_window = other_scope.GetFrame().DomWindow();
  ASSERT_TRUE(main_window);
  ASSERT_TRUE(other_window);

  Node* main_node = main_scope.GetDocument().documentElement();
  Node* other_node = other_scope.GetDocument().documentElement();
  ASSERT_TRUE(main_node);
  ASSERT_TRUE(other_node);

  EXPECT_TRUE(Performance::CanExposeNode(main_node, main_window));
  EXPECT_TRUE(Performance::CanExposeNode(other_node, other_window));
  EXPECT_FALSE(Performance::CanExposeNode(other_node, main_window));
  EXPECT_FALSE(Performance::CanExposeNode(main_node, other_window));
  EXPECT_FALSE(Performance::CanExposeNode(main_node, nullptr));

  auto* main_performance = DOMWindowPerformance::performance(*main_window);
  PerformanceEventTiming* entry = PerformanceEventTiming::Create(
      AtomicString("pointerdown"),
      PerformanceEventTiming::EventTimingReportingInfo{}, false, main_window,
      main_performance->NavigationId().web_exposed_id);
  entry->SetTarget(other_node);
  EXPECT_EQ(nullptr, entry->target());

  entry->SetTarget(main_node);
  EXPECT_EQ(main_node, entry->target());
}

namespace {

class FakeDeclarativePerformanceObserverHost final
    : public mojom::blink::DeclarativePerformanceObserverHost {
 public:
  void Bind(mojo::ScopedMessagePipeHandle pipe) {
    ++bind_count_;
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingReceiver<mojom::blink::DeclarativePerformanceObserverHost>(
            std::move(pipe)));
    receiver_.set_disconnect_handler(
        BindOnce([](int* disconnect_count) { ++(*disconnect_count); },
                 Unretained(&disconnect_count_)));
  }

  void DidObservePerformanceEntries(
      Vector<mojom::blink::DeclarativePerformanceEntryPtr> entries) override {
    ++ipc_count_;
    for (auto& entry : entries) {
      if (entry->is_navigation()) {
        navigation_entries_.push_back(std::move(entry->get_navigation()));
      }
    }
  }

  void FlushReceiverForTesting() {
    if (receiver_.is_bound()) {
      receiver_.FlushForTesting();
    }
  }

  int bind_count() const { return bind_count_; }
  int disconnect_count() const { return disconnect_count_; }
  int ipc_count() const { return ipc_count_; }
  const Vector<mojom::blink::PerformanceNavigationTimingDataPtr>&
  navigation_entries() const {
    return navigation_entries_;
  }

 private:
  int bind_count_ = 0;
  int disconnect_count_ = 0;
  int ipc_count_ = 0;
  Vector<mojom::blink::PerformanceNavigationTimingDataPtr> navigation_entries_;
  mojo::Receiver<mojom::blink::DeclarativePerformanceObserverHost> receiver_{
      this};
};

mojom::blink::ResourceTimingInfoPtr MakeNavigationResourceTimingInfo(
    base::TimeTicks time_origin) {
  auto load_timing = network::mojom::blink::LoadTimingInfo::New();
  load_timing->connect_timing =
      network::mojom::blink::LoadTimingInfoConnectTiming::New();

  auto info = mojom::blink::ResourceTimingInfo::New();
  info->name = "https://example.com/navigation";
  info->start_time = time_origin;
  info->timing = std::move(load_timing);
  info->response_end = time_origin + base::Milliseconds(10);
  info->allow_timing_details = true;
  info->is_secure_transport = true;
  info->response_status = 200;
  return info;
}

}  // namespace

class DeclarativeNavigationSnapshotTest : public PageTestBase {
 public:
  DeclarativeNavigationSnapshotTest()
      : PageTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  void SetUp() override {
    SetupPageWithClients(/*chrome_client=*/nullptr,
                         MakeGarbageCollected<SingleChildLocalFrameClient>());
  }

  void TearDown() override {
    RemoveHost();
    PageTestBase::TearDown();
  }

  void CommitDocumentWithPerformanceObserverHeader(
      const char* header_value =
          "report-to=\"sink\", entry-types=(navigation)") {
    // Suppress observer snapshots triggered during synthetic empty-HTML load
    // inside `NavigateTo()` so each test controls the exact sequence after
    // installing `FakeDeclarativePerformanceObserverHost`.
    ScopedDeclarativePerformanceObserverForTest suppress_during_commit(false);
    HashMap<String, String> headers;
    if (header_value) {
      headers.Set("Performance-Observer", header_value);
    }
    NavigateTo(KURL("https://example.com/nav.html"), headers);
  }

  void InstallHost(FakeDeclarativePerformanceObserverHost* host = nullptr,
                   LocalFrame* frame = nullptr) {
    FakeDeclarativePerformanceObserverHost* target = host ? host : &host_;
    LocalFrame& target_frame = frame ? *frame : GetFrame();
    target_frame.GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::DeclarativePerformanceObserverHost::Name_,
        BindRepeating(
            [](FakeDeclarativePerformanceObserverHost* target_host,
               mojo::ScopedMessagePipeHandle pipe) {
              target_host->Bind(std::move(pipe));
            },
            Unretained(target)));
  }

  void RemoveHost(LocalFrame* frame = nullptr) {
    LocalFrame& target_frame = frame ? *frame : GetFrame();
    target_frame.GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::DeclarativePerformanceObserverHost::Name_, {});
  }

  WindowPerformance* GetWindowPerformance(LocalFrame* frame = nullptr) {
    LocalFrame& target_frame = frame ? *frame : GetFrame();
    return DOMWindowPerformance::performance(*target_frame.DomWindow());
  }

  WindowPerformance* CreateNavigationTiming(LocalFrame* frame = nullptr) {
    WindowPerformance* performance = GetWindowPerformance(frame);
    performance->CreateNavigationTimingInstance(
        MakeNavigationResourceTimingInfo(performance->GetTimeOriginInternal()));
    return performance;
  }

  WindowPerformance* StartObservedNavigation() {
    CommitDocumentWithPerformanceObserverHeader();
    InstallHost();
    return CreateNavigationTiming();
  }

  FakeDeclarativePerformanceObserverHost host_;
};

TEST_F(DeclarativeNavigationSnapshotTest,
       SendsNothingWithoutValidNavigationObserverHeader) {
  for (const char* header : {
           static_cast<const char*>(nullptr),
           "entry-types=(navigation)",
           "report-to=\"\", entry-types=(navigation)",
           "report-to=\"sink\", entry-types=(mark largest-contentful-paint)",
           "report-to=\"navigation-sink\", entry-types=(\"mark\")",
           "report-to=\"sink\", entry-types=(\"mark\"), "
           "include-user-timing=(\"navigation-start\")",
       }) {
    CommitDocumentWithPerformanceObserverHeader(header);
    ScopedDeclarativePerformanceObserverForTest enable_observer(true);
    FakeDeclarativePerformanceObserverHost host;
    InstallHost(&host);

    WindowPerformance* performance = CreateNavigationTiming();
    performance->OnBodyLoadFinished(/*encoded_body_size=*/128,
                                    /*decoded_body_size=*/256);
    performance->NotifyNavigationTimingToObservers();
    FastForwardBy(Performance::kBufferTimerDelay);
    host.FlushReceiverForTesting();
    RemoveHost();

    EXPECT_EQ(host.bind_count(), 0);
    EXPECT_EQ(host.ipc_count(), 0);
    EXPECT_THAT(host.navigation_entries(), testing::IsEmpty());
  }
}

TEST_F(DeclarativeNavigationSnapshotTest, IgnoresSubframeNavigationSnapshots) {
  CommitDocumentWithPerformanceObserverHeader();
  {
    ScopedDeclarativePerformanceObserverForTest suppress_during_commit(false);
    SetBodyInnerHTML("<iframe id=\"child\"></iframe>");
  }
  LocalFrame* child_frame =
      DynamicTo<LocalFrame>(GetFrame().Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  ASSERT_FALSE(child_frame->IsOutermostMainFrame());

  {
    ScopedDeclarativePerformanceObserverForTest suppress_during_commit(false);
    auto params = WebNavigationParams::CreateWithEmptyHTMLForTesting(
        KURL("https://example.com/subframe.html"));
    params->response.SetHttpHeaderField(
        AtomicString("Performance-Observer"),
        AtomicString("report-to=\"sink\", entry-types=(navigation)"));
    MockPolicyContainerHost mock_policy_container_host;
    params->policy_container = std::make_unique<WebPolicyContainer>(
        WebPolicyContainerPolicies(),
        mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
    child_frame->Loader().CommitNavigation(std::move(params),
                                           /*extra_data=*/nullptr);
    test::RunPendingTasks();
  }

  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  FakeDeclarativePerformanceObserverHost child_host;
  InstallHost();
  InstallHost(&child_host, child_frame);

  WindowPerformance* child_performance = CreateNavigationTiming(child_frame);
  Performance::NotifyDeclarativeNavigationTimingChanged(
      child_frame, /*flush_immediately=*/true);
  child_performance->NotifyNavigationTimingToObservers();
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();
  child_host.FlushReceiverForTesting();
  RemoveHost(child_frame);

  EXPECT_EQ(child_host.bind_count(), 0);
  EXPECT_EQ(child_host.ipc_count(), 0);
  EXPECT_THAT(child_host.navigation_entries(), testing::IsEmpty());
  EXPECT_EQ(host_.bind_count(), 0);
  EXPECT_THAT(host_.navigation_entries(), testing::IsEmpty());
}

// Fast navigations coalesce commit and body-load updates onto the batch timer
// so that `loadEventEnd` delivers everything in a single IPC.
TEST_F(DeclarativeNavigationSnapshotTest,
       CoalescesCommitAndBodyUpdatesBeforeLoadEventEnd) {
  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  WindowPerformance* performance = StartObservedNavigation();
  performance->OnBodyLoadFinished(/*encoded_body_size=*/512,
                                  /*decoded_body_size=*/1024);

  base::TimeTicks time_origin = performance->GetTimeOriginInternal();
  DocumentLoadTimingValues* load_timing_values =
      GetDocument().Loader()->GetTiming().GetDocumentLoadTimingValues();
  load_timing_values->load_event_start = time_origin + base::Milliseconds(20);
  load_timing_values->load_event_end = time_origin + base::Milliseconds(30);
  performance->NotifyNavigationTimingToObservers();
  host_.FlushReceiverForTesting();

  EXPECT_EQ(host_.ipc_count(), 1);
  ASSERT_EQ(host_.navigation_entries().size(), 1u);
  EXPECT_EQ(host_.navigation_entries()[0]->resource->encoded_body_size, 512u);
  EXPECT_EQ(host_.navigation_entries()[0]->resource->decoded_body_size, 1024u);
  EXPECT_EQ(host_.navigation_entries()[0]->resource->response_status, 200u);
  EXPECT_NEAR(host_.navigation_entries()[0]->load_event_end, 30.0, 1.0);
}

TEST_F(DeclarativeNavigationSnapshotTest,
       SendsUpdatedSnapshotWhenConfidenceArrivesAfterLoad) {
  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  WindowPerformance* performance = StartObservedNavigation();
  performance->NotifyNavigationTimingToObservers();

  GetFrame().SetNavigationConfidence(
      /*randomized_trigger_rate=*/0.5, mojom::blink::ConfidenceLevel::kHigh);
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();

  ASSERT_EQ(host_.navigation_entries().size(), 2u);
  EXPECT_FALSE(host_.navigation_entries()[0]->confidence);
  ASSERT_TRUE(host_.navigation_entries()[1]->confidence);
  EXPECT_DOUBLE_EQ(
      host_.navigation_entries()[1]->confidence->randomized_trigger_rate, 0.5);
  EXPECT_EQ(host_.navigation_entries()[1]->confidence->value,
            mojom::blink::ConfidenceLevel::kHigh);
}

TEST_F(DeclarativeNavigationSnapshotTest,
       DefersSnapshotUntilPrerenderActivation) {
  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  InstallHost();

  GetPage().SetIsPrerendering(true);
  NavigateTo(KURL("https://example.com/prerender.html"),
             {{"Performance-Observer",
               "report-to=\"sink\", entry-types=(navigation)"}});
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();
  EXPECT_EQ(host_.bind_count(), 0);
  EXPECT_THAT(host_.navigation_entries(), testing::IsEmpty());

  auto activation_params = mojom::blink::PrerenderPageActivationParams::New(
      mojom::blink::WasActivatedOption::kNo,
      GetWindowPerformance()->GetTimeOriginInternal() + base::Milliseconds(45),
      /*view_transition_state=*/std::nullopt);
  GetDocument().ActivateForPrerendering(*activation_params,
                                        /*should_unblock_scripts=*/false);
  host_.FlushReceiverForTesting();

  ASSERT_EQ(host_.navigation_entries().size(), 1u);
  EXPECT_NEAR(host_.navigation_entries()[0]->activation_start, 45.0, 1.0);
}

TEST_F(DeclarativeNavigationSnapshotTest,
       MarksNavigationDirtyOnIntermediateDomMilestones) {
  CommitDocumentWithPerformanceObserverHeader();
  GetDocument().SetReadyState(Document::kLoading);
  DocumentTimingValues* doc_timing_values =
      GetDocument().GetTiming().GetDocumentTimingValues();
  doc_timing_values->dom_interactive = base::TimeTicks();
  doc_timing_values->dom_complete = base::TimeTicks();

  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  InstallHost();
  WindowPerformance* performance = CreateNavigationTiming();
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();
  ASSERT_EQ(host_.navigation_entries().size(), 1u);
  EXPECT_EQ(host_.navigation_entries()[0]->dom_interactive, 0.0);
  EXPECT_EQ(host_.navigation_entries()[0]->dom_complete, 0.0);

  FastForwardBy(base::Milliseconds(10));
  GetDocument().SetReadyState(Document::kInteractive);
  performance->FlushPerformanceEntries();
  host_.FlushReceiverForTesting();
  ASSERT_EQ(host_.navigation_entries().size(), 2u);
  EXPECT_GT(host_.navigation_entries()[1]->dom_interactive, 0.0);
  EXPECT_EQ(host_.navigation_entries()[1]->dom_complete, 0.0);

  FastForwardBy(base::Milliseconds(10));
  GetDocument().SetReadyState(Document::kComplete);
  performance->FlushPerformanceEntries();
  host_.FlushReceiverForTesting();
  ASSERT_EQ(host_.navigation_entries().size(), 3u);
  EXPECT_GT(host_.navigation_entries()[2]->dom_complete, 0.0);
}

TEST_F(DeclarativeNavigationSnapshotTest,
       MarksNavigationDirtyOnLoadEventStart) {
  CommitDocumentWithPerformanceObserverHeader();
  DocumentLoadTimingValues* load_timing_values =
      GetDocument().Loader()->GetTiming().GetDocumentLoadTimingValues();
  load_timing_values->load_event_start = base::TimeTicks();
  load_timing_values->load_event_end = base::TimeTicks();

  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  InstallHost();
  WindowPerformance* performance = CreateNavigationTiming();
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();
  ASSERT_EQ(host_.navigation_entries().size(), 1u);
  EXPECT_EQ(host_.navigation_entries()[0]->load_event_start, 0.0);

  FastForwardBy(base::Milliseconds(10));
  GetDocument().Loader()->GetTiming().MarkLoadEventStart();
  performance->FlushPerformanceEntries();
  host_.FlushReceiverForTesting();

  ASSERT_EQ(host_.navigation_entries().size(), 2u);
  EXPECT_GT(host_.navigation_entries()[1]->load_event_start, 0.0);
  EXPECT_EQ(host_.navigation_entries()[1]->load_event_end, 0.0);
}

TEST_F(DeclarativeNavigationSnapshotTest,
       PreservesNotRestoredReasonsAcrossTeardownAndFrameOverwrite) {
  CommitDocumentWithPerformanceObserverHeader();
  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  ScopedBackForwardCacheNotRestoredReasonsForTest enable_nrr(true);
  InstallHost();

  auto root_details = mojom::blink::SameOriginBfcacheNotRestoredDetails::New();
  root_details->url = KURL("https://example.com/nav.html");
  auto nrr = mojom::blink::BackForwardCacheNotRestoredReasons::New();
  nrr->reasons.push_back(mojom::blink::BFCacheBlockingDetailedReason::New(
      "websocket", /*source=*/nullptr));
  nrr->same_origin_details = std::move(root_details);
  GetFrame().SetNotRestoredReasons(std::move(nrr));

  WindowPerformance* performance = CreateNavigationTiming();
  performance->NotifyNavigationTimingToObservers();
  host_.FlushReceiverForTesting();
  ASSERT_EQ(host_.navigation_entries().size(), 1u);
  ASSERT_TRUE(host_.navigation_entries()[0]->not_restored_reasons);

  // Simulate a late confidence update followed by a same-frame cross-document
  // commit overwriting `LocalFrame::not_restored_reasons_` before teardown.
  GetFrame().SetNavigationConfidence(
      /*randomized_trigger_rate=*/0.5, mojom::blink::ConfidenceLevel::kHigh);
  GetFrame().SetNotRestoredReasons(nullptr);
  NavigateTo(KURL("https://example.com/next.html"));
  host_.FlushReceiverForTesting();

  ASSERT_EQ(host_.navigation_entries().size(), 2u);
  ASSERT_TRUE(host_.navigation_entries()[1]->not_restored_reasons);
  ASSERT_TRUE(host_.navigation_entries()[1]->not_restored_reasons->reasons);
  ASSERT_EQ(
      host_.navigation_entries()[1]->not_restored_reasons->reasons->size(), 1u);
  EXPECT_EQ((*host_.navigation_entries()[1]->not_restored_reasons->reasons)[0]
                ->reason,
            "websocket");
  ASSERT_TRUE(host_.navigation_entries()[1]->confidence);
}

TEST_F(DeclarativeNavigationSnapshotTest,
       ClearForWindowReuseResetsDirtyNavigationAndHostState) {
  ScopedDeclarativePerformanceObserverForTest enable_observer(true);
  InstallHost();

  // Cache a negative header decision on the initial empty document (no
  // `Performance-Observer` header), then reuse the same `LocalDOMWindow` for
  // an observed navigation via `ClearForReuse()`.
  WindowPerformance* initial_performance = CreateNavigationTiming();
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();
  EXPECT_EQ(host_.bind_count(), 0);
  EXPECT_THAT(host_.navigation_entries(), testing::IsEmpty());

  GetFrame().DomWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::Create(KURL("https://example.com/nav.html")));
  CommitDocumentWithPerformanceObserverHeader();
  WindowPerformance* performance = GetWindowPerformance();
  ASSERT_EQ(performance, initial_performance);

  // Clearing the cached `false` decision allows the reused window to bind a
  // host and deliver snapshots.
  CreateNavigationTiming();
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();
  ASSERT_EQ(host_.bind_count(), 1);
  ASSERT_EQ(host_.navigation_entries().size(), 1u);
  EXPECT_EQ(host_.disconnect_count(), 0);

  // Queue another dirty update, then dispose via `ClearForWindowReuse()`: the
  // pending timer must not fire and the bound Mojo pipe must disconnect.
  performance->OnBodyLoadFinished(/*encoded_body_size=*/128,
                                  /*decoded_body_size=*/256);
  performance->ClearForWindowReuse();
  FastForwardBy(Performance::kBufferTimerDelay);
  test::RunPendingTasks();
  host_.FlushReceiverForTesting();
  EXPECT_EQ(host_.disconnect_count(), 1);
  EXPECT_EQ(host_.navigation_entries().size(), 1u);

  // A subsequent navigation on the reused `WindowPerformance` binds a fresh
  // host and delivers snapshots.
  CreateNavigationTiming();
  FastForwardBy(Performance::kBufferTimerDelay);
  host_.FlushReceiverForTesting();
  EXPECT_EQ(host_.bind_count(), 2);
  EXPECT_EQ(host_.navigation_entries().size(), 2u);
}

}  // namespace blink
