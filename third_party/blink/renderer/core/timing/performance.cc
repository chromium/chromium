/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2012 Intel Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/timing/performance.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/check_op.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/no_destructor.h"
#include "base/not_fatal_until.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "base/values.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/permissions_policy/document_policy_feature.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/declarative_performance_observer.mojom-blink.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/web_v8_value_converter.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_object_builder.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_performance_mark_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_performance_measure_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_profiler_init_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_double_string.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_performancemeasureoptions_string.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_timing.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/dom_high_res_time_stamp.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/event_target_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/loader/document_load_timing.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/timing/back_forward_cache_restoration.h"
#include "third_party/blink/renderer/core/timing/background_tracing_helper.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/interaction_contentful_paint.h"
#include "third_party/blink/renderer/core/timing/largest_contentful_paint.h"
#include "third_party/blink/renderer/core/timing/layout_shift.h"
#include "third_party/blink/renderer/core/timing/measure_memory/measure_memory_controller.h"
#include "third_party/blink/renderer/core/timing/performance_container_timing.h"
#include "third_party/blink/renderer/core/timing/performance_element_timing.h"
#include "third_party/blink/renderer/core/timing/performance_entry.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/core/timing/performance_long_task_timing.h"
#include "third_party/blink/renderer/core/timing/performance_mark.h"
#include "third_party/blink/renderer/core/timing/performance_measure.h"
#include "third_party/blink/renderer/core/timing/performance_navigation_timing.h"
#include "third_party/blink/renderer/core/timing/performance_observer.h"
#include "third_party/blink/renderer/core/timing/performance_paint_timing.h"
#include "third_party/blink/renderer/core/timing/performance_resource_timing.h"
#include "third_party/blink/renderer/core/timing/performance_scroll_timing.h"
#include "third_party/blink/renderer/core/timing/performance_server_timing.h"
#include "third_party/blink/renderer/core/timing/performance_soft_navigation.h"
#include "third_party/blink/renderer/core/timing/performance_user_timing.h"
#include "third_party/blink/renderer/core/timing/profiler.h"
#include "third_party/blink/renderer/core/timing/profiler_group.h"
#include "third_party/blink/renderer/core/timing/time_clamper.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_load_timing.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_timing_utils.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_remote.h"
#include "third_party/blink/renderer/platform/network/http_parsers.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-metrics.h"

namespace blink {

namespace {

// LongTask API can be a source of many events. Filter on Performance object
// level before reporting to UKM to smooth out recorded events over all pages.
constexpr size_t kLongTaskUkmSampleInterval = 100;

const char kParserPausingCalledAfterResumimg[] =
    "Blink.HTMLParsing.IsParserPausingCalledAfterResuming";

const char kParserResumeByUserTiming[] =
    "Blink.HTMLParsing.ResumedByUserTiming";

const char kParserResumingCalledBeforePausing[] =
    "Blink.HTMLParsing.IsParserResumingCalledBeforePausing";

bool IsMeasureOptionsEmpty(const PerformanceMeasureOptions& options) {
  return !options.hasDetail() && !options.hasEnd() && !options.hasStart() &&
         !options.hasDuration();
}

base::TimeDelta GetUnixAtZeroMonotonic(const base::Clock* clock) {
  base::TimeDelta unix_time_now = clock->Now() - base::Time::UnixEpoch();
  base::TimeDelta time_since_origin = base::TimeTicks::Now().since_origin();
  return unix_time_now - time_since_origin;
}

void RecordLongTaskUkm(ExecutionContext* execution_context,
                       base::TimeDelta start_time,
                       base::TimeDelta duration) {
  v8::metrics::LongTaskStats stats =
      v8::metrics::LongTaskStats::Get(execution_context->GetIsolate());
  // TODO(cbruni, 1275056): Filter out stats without v8_execute_us.
  ukm::builders::PerformanceAPI_LongTask(execution_context->UkmSourceID())
      .SetStartTime(start_time.InMilliseconds())
      .SetDuration(duration.InMicroseconds())
      .SetDuration_V8_GC(stats.gc_full_atomic_wall_clock_duration_us +
                         stats.gc_full_incremental_wall_clock_duration_us +
                         stats.gc_young_wall_clock_duration_us)
      .SetDuration_V8_GC_Full_Atomic(
          stats.gc_full_atomic_wall_clock_duration_us)
      .SetDuration_V8_GC_Full_Incremental(
          stats.gc_full_incremental_wall_clock_duration_us)
      .SetDuration_V8_GC_Young(stats.gc_young_wall_clock_duration_us)
      .SetDuration_V8_Execute(stats.v8_execute_us)
      .Record(execution_context->UkmRecorder());
}

PerformanceEntry::EntryType kDroppableEntryTypes[] = {
    PerformanceEntry::kResource,
    PerformanceEntry::kLongTask,
    PerformanceEntry::kElement,
    PerformanceEntry::kEvent,
    PerformanceEntry::kLayoutShift,
    PerformanceEntry::kLargestContentfulPaint,
    PerformanceEntry::kBackForwardCacheRestoration,
    PerformanceEntry::kSoftNavigation,
    PerformanceEntry::kInteractionContentfulPaint,
    PerformanceEntry::kScroll,
    PerformanceEntry::kContainer,
};

void SwapEntries(PerformanceEntryVector& entries,
                 int leftIndex,
                 int rightIndex) {
  auto tmp = entries[leftIndex];
  entries[leftIndex] = entries[rightIndex];
  entries[rightIndex] = tmp;
}

inline bool CheckName(const PerformanceEntry* entry,
                      const AtomicString& maybe_name) {
  // If we're not filtering by name, then any entry matches.
  if (!maybe_name) {
    return true;
  }
  return entry->name() == maybe_name;
}

void NotifyParserResume(Document* document, bool is_resumed_by_user_timing) {
  document->NotifyParserResumeByUserTiming();
  base::UmaHistogramBoolean(kParserResumeByUserTiming,
                            is_resumed_by_user_timing);
}

}  // namespace

PerformanceEntryVector MergePerformanceEntryVectors(
    const PerformanceEntryVector& first_entry_vector,
    const PerformanceEntryVector& second_entry_vector,
    const AtomicString& maybe_name,
    ExecutionContext* context) {
  auto second_it = second_entry_vector.CheckedBegin();
  auto second_end = second_entry_vector.CheckedEnd();

  // Advance the second iterator past any entries with disallowed names.
  while (second_it != second_end && !CheckName(*second_it, maybe_name)) {
    ++second_it;
  }
  if (second_it == second_end) {
    return first_entry_vector;
  }
  if (context) {
    if (const auto* counters = PerformanceEntry::GetUseCountersForType(
            static_cast<PerformanceEntry::EntryType>(
                (*second_it)->EntryTypeEnum()))) {
      UseCounter::Count(context, counters->potentially_observed);
    }
  }

  PerformanceEntryVector merged_entries;
  merged_entries.reserve(first_entry_vector.size() +
                         second_entry_vector.size());

  auto first_it = first_entry_vector.CheckedBegin();
  auto first_end = first_entry_vector.CheckedEnd();

  auto PushBackSecondIteratorAndAdvance = [&]() {
    DCHECK(CheckName(*second_it, maybe_name));
    merged_entries.push_back(*second_it);
    ++second_it;
    while (second_it != second_end && !CheckName(*second_it, maybe_name)) {
      ++second_it;
    }
  };

  // What follows is based roughly on a reference implementation of std::merge,
  // except that after copying a value from the second iterator, it must also
  // advance the second iterator past any entries with disallowed names.

  while (first_it != first_end) {
    // If the second iterator has ended, just copy the rest of the contents
    // from the first iterator.
    if (second_it == second_end) {
      std::copy(first_it, first_end, std::back_inserter(merged_entries));
      break;
    }

    // Add an entry to the result vector from either the first or second
    // iterator, whichever has an earlier time. The first iterator wins ties.
    if (PerformanceEntry::StartTimeCompareLessThan(*second_it, *first_it)) {
      PushBackSecondIteratorAndAdvance();
    } else {
      DCHECK(CheckName(*first_it, maybe_name));
      merged_entries.push_back(*first_it);
      ++first_it;
    }
  }

  // If there are still entries in the second iterator after the first iterator
  // has ended, copy all remaining entries that have allowed names.
  while (second_it != second_end) {
    PushBackSecondIteratorAndAdvance();
  }

  return merged_entries;
}

using PerformanceObserverVector = HeapVector<Member<PerformanceObserver>>;

constexpr size_t kDefaultResourceTimingBufferSize = 250;
constexpr size_t kDefaultEventTimingBufferSize = 150;
constexpr size_t kDefaultContainerTimingBufferSize = 150;
constexpr size_t kDefaultElementTimingBufferSize = 150;
constexpr size_t kDefaultScrollTimingBufferSize = 150;
constexpr size_t kDefaultLayoutShiftBufferSize = 150;
constexpr size_t kDefaultLargestContenfulPaintSize = 150;
constexpr size_t kDefaultInteractionContenfulPaintSize = 150;
constexpr size_t kDefaultLongTaskBufferSize = 200;
constexpr size_t kDefaultLongAnimationFrameBufferSize = 200;
constexpr size_t kDefaultBackForwardCacheRestorationBufferSize = 200;
constexpr size_t kDefaultSoftNavigationBufferSize = 50;

class Performance::DeclarativePerformanceObserverReporter final
    : public GarbageCollected<
          Performance::DeclarativePerformanceObserverReporter> {
 public:
  DeclarativePerformanceObserverReporter(
      Performance* performance,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      ExecutionContext* context)
      : performance_(performance),
        flush_timer_(std::move(task_runner),
                     this,
                     &DeclarativePerformanceObserverReporter::FlushTimerFired),
        host_(context) {}

  bool IsDisposed() const { return state_ == State::kDisposed; }

  void BufferEntry(mojom::blink::DeclarativePerformanceEntryPtr entry) {
    if (state_ != State::kActive) {
      return;
    }
    batched_entries_.push_back(std::move(entry));
    ScheduleFlushIfNeeded();
  }

  void MarkNavigationTimingDirty(bool flush_immediately) {
    if (state_ != State::kActive) {
      return;
    }
    navigation_timing_dirty_ = true;
    if (flush_immediately) {
      Flush();
    } else {
      ScheduleFlushIfNeeded();
    }
  }

  void Flush() {
    if (state_ != State::kActive) {
      return;
    }
    flush_timer_.Stop();
    auto* window =
        DynamicTo<LocalDOMWindow>(performance_->GetExecutionContext());
    LocalFrame* frame = window ? window->GetFrame() : nullptr;
    if (!frame) {
      navigation_timing_dirty_ = false;
      batched_entries_.clear();
      return;
    }
    if (std::exchange(navigation_timing_dirty_, false) &&
        performance_->navigation_timing_) {
      batched_entries_.push_back(
          mojom::blink::DeclarativePerformanceEntry::NewNavigation(
              performance_->navigation_timing_->ToNavigationTimingData()));
    }
    if (batched_entries_.empty()) {
      return;
    }

    if (!host_.is_bound()) {
      frame->GetBrowserInterfaceBroker().GetInterface(
          host_.BindNewPipeAndPassReceiver(
              frame->GetTaskRunner(TaskType::kInternalDefault)));
      // The browser intentionally drops the PendingReceiver when no observer is
      // active for this document, so a disconnect disables further reporting
      // rather than recovering from a browser crash.
      host_.set_disconnect_handler(
          BindOnce(&DeclarativePerformanceObserverReporter::OnHostDisconnected,
                   WrapWeakPersistent(this)));
    }
    // Delivery from `LocalDOMWindow::FrameDestroyed()` is best-effort relative
    // to `DidCommitProvisionalLoad` because `host_` uses the non-associated
    // BrowserInterfaceBroker pipe (tracked under crbug.com/540538591).
    host_->DidObservePerformanceEntries(std::move(batched_entries_));
    batched_entries_.clear();
  }

  // Stops the flush timer and closes the Mojo pipe immediately so neither can
  // fire across `LocalDOMWindow` reuse before Oilpan reclaims this object.
  void Dispose() {
    state_ = State::kDisposed;
    navigation_timing_dirty_ = false;
    flush_timer_.Stop();
    batched_entries_.clear();
    host_.reset();
  }

  void Trace(Visitor* visitor) const {
    visitor->Trace(performance_);
    visitor->Trace(flush_timer_);
    visitor->Trace(host_);
  }

 private:
  enum class State {
    kActive,
    kDisposed,
  };

  void ScheduleFlushIfNeeded() {
    if (!flush_timer_.IsActive()) {
      flush_timer_.StartOneShot(Performance::kBufferTimerDelay, FROM_HERE);
    }
  }

  void FlushTimerFired(TimerBase*) { Flush(); }

  void OnHostDisconnected() { Dispose(); }

  Member<Performance> performance_;
  Vector<mojom::blink::DeclarativePerformanceEntryPtr> batched_entries_;
  HeapTaskRunnerTimer<DeclarativePerformanceObserverReporter> flush_timer_;
  HeapMojoRemote<mojom::blink::DeclarativePerformanceObserverHost> host_;
  State state_ = State::kActive;
  bool navigation_timing_dirty_ = false;
};

Performance::Performance(
    base::TimeTicks time_origin,
    bool cross_origin_isolated_capability,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    ExecutionContext* context)
    : resource_timing_buffer_size_limit_(kDefaultResourceTimingBufferSize),
      back_forward_cache_restoration_buffer_size_limit_(
          kDefaultBackForwardCacheRestorationBufferSize),
      event_timing_buffer_max_size_(kDefaultEventTimingBufferSize),
      container_timing_buffer_max_size_(kDefaultContainerTimingBufferSize),
      element_timing_buffer_max_size_(kDefaultElementTimingBufferSize),
      scroll_timing_buffer_max_size_(kDefaultScrollTimingBufferSize),
      user_timing_(nullptr),
      time_origin_(time_origin),
      cross_origin_isolated_capability_(cross_origin_isolated_capability),
      observer_filter_options_(PerformanceEntry::kInvalid),
      task_runner_(std::move(task_runner)),
      deliver_observations_timer_(task_runner_,
                                  this,
                                  &Performance::DeliverObservationsTimerFired),
      resource_timing_buffer_full_timer_(
          task_runner_,
          this,
          &Performance::FireResourceTimingBufferFull) {
  unix_at_zero_monotonic_ =
      GetUnixAtZeroMonotonic(base::DefaultClock::GetInstance());
  // |context| may be null in tests.
  if (context) {
    background_tracing_helper_ =
        MakeGarbageCollected<BackgroundTracingHelper>(context);
  }
  // Initialize the map of dropped entry types only with those which could be
  // dropped (saves some unnecessary 0s).
  for (const auto type : kDroppableEntryTypes) {
    dropped_entries_count_map_.insert(type, 0);
  }
}

Performance::~Performance() = default;

const AtomicString& Performance::InterfaceName() const {
  return event_target_names::kPerformance;
}

PerformanceTiming* Performance::timing() const {
  return nullptr;
}

PerformanceNavigation* Performance::navigation() const {
  return nullptr;
}

MemoryInfo* Performance::memory(ScriptState*) const {
  return nullptr;
}

SpeculationData* Performance::getSpeculations() {
  return nullptr;
}

EventCounts* Performance::eventCounts() {
  return nullptr;
}

ScriptPromise<MemoryMeasurement> Performance::measureUserAgentSpecificMemory(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  return MeasureMemoryController::StartMeasurement(script_state,
                                                   exception_state);
}

DOMHighResTimeStamp Performance::timeOrigin() const {
  DCHECK(!time_origin_.is_null());
  base::TimeDelta time_origin_from_zero_monotonic =
      time_origin_ - base::TimeTicks();
  return ClampTimeResolution(
      unix_at_zero_monotonic_ + time_origin_from_zero_monotonic,
      cross_origin_isolated_capability_);
}

PerformanceEntryVector Performance::getEntries() {
  return GetEntriesForCurrentFrame();
}

PerformanceEntryVector Performance::GetEntriesForCurrentFrame(
    const AtomicString& maybe_name) {
  ExecutionContext* context = GetExecutionContext();
  UseCounter::Count(context, WebFeature::kPerformanceGetEntriesWithoutType);
  PerformanceEntryVector entries;

  entries = MergePerformanceEntryVectors(entries, resource_timing_buffer_,
                                         maybe_name, context);
  if (first_input_timing_) {
    entries = MergePerformanceEntryVectors(entries, {first_input_timing_},
                                           maybe_name, context);
  }
  // This extra checking is needed when WorkerPerformance
  // calls this method.
  if (navigation_timing_) {
    entries = MergePerformanceEntryVectors(entries, {navigation_timing_},
                                           maybe_name, context);
  }

  if (first_paint_timing_) {
    entries = MergePerformanceEntryVectors(entries, {first_paint_timing_},
                                           maybe_name, context);
  }
  if (first_contentful_paint_timing_) {
    entries = MergePerformanceEntryVectors(
        entries, {first_contentful_paint_timing_}, maybe_name, context);
  }

  entries = MergePerformanceEntryVectors(
      entries, back_forward_cache_restoration_buffer_, maybe_name, context);

  if (soft_navigation_buffer_.size()) {
    entries = MergePerformanceEntryVectors(entries, soft_navigation_buffer_,
                                           maybe_name, context);
  }

  if (long_animation_frame_buffer_.size()) {
    entries = MergePerformanceEntryVectors(
        entries, long_animation_frame_buffer_, maybe_name, context);
  }

  if (visibility_state_buffer_.size()) {
    entries = MergePerformanceEntryVectors(entries, visibility_state_buffer_,
                                           maybe_name, context);
  }

  // `user_timing_` is the largest in size, in order to keep
  // `MergePerformanceEntryVectors` performant, carry out the merge in
  // the end.
  if (user_timing_) {
    if (maybe_name) {
      // UserTiming already stores lists of marks and measures by name, so
      // requesting them directly is much more efficient than getting the full
      // lists of marks and measures and then filtering during the merge.
      entries = MergePerformanceEntryVectors(
          entries, user_timing_->GetMarks(maybe_name), g_null_atom, context);
      entries = MergePerformanceEntryVectors(
          entries, user_timing_->GetMeasures(maybe_name), g_null_atom, context);
    } else {
      entries = MergePerformanceEntryVectors(entries, user_timing_->GetMarks(),
                                             g_null_atom, context);
      entries = MergePerformanceEntryVectors(
          entries, user_timing_->GetMeasures(), g_null_atom, context);
    }
  }

  return entries;
}

PerformanceEntryVector Performance::getBufferedEntriesByType(
    const AtomicString& entry_type) {
  PerformanceEntry::EntryType type =
      PerformanceEntry::ToEntryTypeEnum(entry_type);
  return getEntriesByTypeInternal(type, /*maybe_name=*/g_null_atom);
}

PerformanceEntryVector Performance::getEntriesByType(
    const AtomicString& entry_type) {
  return GetEntriesByTypeForCurrentFrame(entry_type);
}

PerformanceEntryVector Performance::GetEntriesByTypeForCurrentFrame(
    const AtomicString& entry_type,
    const AtomicString& maybe_name) {
  UseCounter::Count(GetExecutionContext(),
                    WebFeature::kPerformanceGetEntriesWithType);
  PerformanceEntry::EntryType type =
      PerformanceEntry::ToEntryTypeEnum(entry_type);
  if (!PerformanceEntry::IsValidTimelineEntryType(type)) {
    PerformanceEntryVector empty_entries;
    if (ExecutionContext* execution_context = GetExecutionContext()) {
      String message = "Deprecated API for given entry type.";
      execution_context->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
          mojom::ConsoleMessageSource::kJavaScript,
          mojom::ConsoleMessageLevel::kWarning, message));
    }
    return empty_entries;
  }
  PerformanceEntryVector entries = getEntriesByTypeInternal(type, maybe_name);
  if (const auto* counters = PerformanceEntry::GetUseCountersForType(type)) {
    UseCounter::Count(GetExecutionContext(), counters->explicitly_requested);
    if (!entries.empty()) {
      UseCounter::Count(GetExecutionContext(), counters->observed);
    }
  }
  return entries;
}

PerformanceEntryVector Performance::getEntriesByTypeInternal(
    PerformanceEntry::EntryType type,
    const AtomicString& maybe_name) {
  // This vector may be used by any cases below which require local storage.
  // Cases which refer to pre-existing vectors may simply set `entries` instead.
  PerformanceEntryVector entries_storage;

  PerformanceEntryVector* entries = &entries_storage;
  bool already_filtered_by_name = false;
  switch (type) {
    case PerformanceEntry::kResource:
      entries = &resource_timing_buffer_;
      break;

    case PerformanceEntry::kContainer:
      entries = &container_timing_buffer_;
      break;

    case PerformanceEntry::kElement:
      entries = &element_timing_buffer_;
      break;

    case PerformanceEntry::kEvent:
      entries = &event_timing_buffer_;
      break;

    case PerformanceEntry::kFirstInput:
      if (first_input_timing_) {
        entries_storage = {first_input_timing_};
      }
      break;

    case PerformanceEntry::kNavigation:
      if (navigation_timing_) {
        entries_storage = {navigation_timing_};
      }
      break;

    case PerformanceEntry::kMark:
      if (user_timing_) {
        if (maybe_name) {
          entries_storage = user_timing_->GetMarks(maybe_name);
          already_filtered_by_name = true;
        } else {
          entries_storage = user_timing_->GetMarks();
        }
      }
      break;

    case PerformanceEntry::kMeasure:
      if (user_timing_) {
        if (maybe_name) {
          entries_storage = user_timing_->GetMeasures(maybe_name);
          already_filtered_by_name = true;
        } else {
          entries_storage = user_timing_->GetMeasures();
        }
      }
      break;

    case PerformanceEntry::kPaint: {
      // TODO(crbug.com/576982828): Ensure FP and FCP presentation callbacks
      // cannot produce FP.startTime > FCP.startTime, so that returning FP
      // before FCP preserves startTime order.
      if (first_paint_timing_) {
        entries_storage.push_back(first_paint_timing_);
      }
      if (first_contentful_paint_timing_) {
        entries_storage.push_back(first_contentful_paint_timing_);
      }
      break;
    }

    case PerformanceEntry::kLongTask:
      entries = &longtask_buffer_;
      break;

    // TaskAttribution & script entries are only associated to longtask entries.
    case PerformanceEntry::kTaskAttribution:
    case PerformanceEntry::kScript:
      break;

    // Scroll entries are buffered and observed via the PerformanceScrollTiming
    // API.
    case PerformanceEntry::kScroll:
      entries = &scroll_timing_buffer_;
      break;

    case PerformanceEntry::kLayoutShift:
      entries = &layout_shift_buffer_;
      break;

    case PerformanceEntry::kLargestContentfulPaint:
      entries = &largest_contentful_paint_buffer_;
      break;

    case PerformanceEntry::kInteractionContentfulPaint:
      entries = &interaction_contentful_paint_buffer_;
      break;

    case PerformanceEntry::kVisibilityState:
      entries = &visibility_state_buffer_;
      break;

    case PerformanceEntry::kBackForwardCacheRestoration:
      entries = &back_forward_cache_restoration_buffer_;
      break;

    case PerformanceEntry::kSoftNavigation:
      entries = &soft_navigation_buffer_;
      break;

    case PerformanceEntry::kLongAnimationFrame:
      entries = &long_animation_frame_buffer_;
      break;

    // Conditional user timing entries are included in other relevant
    // Performance entries. They are not retrievable through Performance
    // interface.
    case PerformanceEntry::kMarkConditional:
    case PerformanceEntry::kMeasureConditional:
      break;

    case PerformanceEntry::kInvalid:
      break;
  }

  DCHECK_NE(entries, nullptr);
  if (!maybe_name || already_filtered_by_name) {
    return *entries;
  }

  PerformanceEntryVector filtered_entries;
  std::copy_if(entries->begin(), entries->end(),
               std::back_inserter(filtered_entries),
               [&](const PerformanceEntry* entry) {
                 return entry->name() == maybe_name;
               });
  return filtered_entries;
}

PerformanceEntryVector Performance::getEntriesByName(
    const AtomicString& name,
    const AtomicString& entry_type) {
  PerformanceEntryVector entries;

  // Get sorted entry list based on provided input.
  if (entry_type.IsNull()) {
    entries = GetEntriesForCurrentFrame(name);
  } else {
    entries = GetEntriesByTypeForCurrentFrame(entry_type, name);
  }

  return entries;
}

void Performance::clearResourceTimings() {
  resource_timing_buffer_.clear();
}

void Performance::setResourceTimingBufferSize(unsigned size) {
  resource_timing_buffer_size_limit_ = size;
}

void Performance::setBackForwardCacheRestorationBufferSizeForTest(
    unsigned size) {
  back_forward_cache_restoration_buffer_size_limit_ = size;
}

void Performance::setEventTimingBufferSizeForTest(unsigned size) {
  event_timing_buffer_max_size_ = size;
}

void Performance::AddResourceTiming(mojom::blink::ResourceTimingInfoPtr info,
                                    const AtomicString& initiator_type) {
  ExecutionContext* context = GetExecutionContext();
  auto* entry = MakeGarbageCollected<PerformanceResourceTiming>(
      std::move(info), initiator_type, time_origin_,
      cross_origin_isolated_capability_, context,
      NavigationId().web_exposed_id);
  NotifyObserversOfEntry(*entry);
  // https://w3c.github.io/resource-timing/#dfn-add-a-performanceresourcetiming-entry
  if (CanAddResourceTimingEntry() &&
      !resource_timing_buffer_full_event_pending_) {
    InsertEntryIntoSortedBuffer(resource_timing_buffer_, *entry);
    return;
  }

  // The Resource Timing entries have a special processing model in which there
  // is a secondary buffer but getting those entries requires handling the
  // buffer full event, and the PerformanceObserver with buffered flag only
  // receives the entries from the primary buffer, so it's ok to increase
  // the dropped entries count here.
  ++(dropped_entries_count_map_.find(PerformanceEntry::kResource)->value);
  if (!resource_timing_buffer_full_event_pending_) {
    resource_timing_buffer_full_event_pending_ = true;
    resource_timing_buffer_full_timer_.StartOneShot(base::TimeDelta(),
                                                    FROM_HERE);
  }
  resource_timing_secondary_buffer_.push_back(entry);
}

// Called after loadEventEnd happens.
void Performance::NotifyNavigationTimingToObservers() {
  if (navigation_timing_) {
    NotifyObserversOfEntry(*navigation_timing_);
    NotifyDeclarativeNavigationTimingChanged(/*flush_immediately=*/true);
  }
}

void Performance::NotifyDeclarativeNavigationTimingChanged(
    bool flush_immediately) {
  if (!navigation_timing_ || !CanReportDeclarativePerformanceEntries()) {
    return;
  }
  auto* window = DynamicTo<LocalDOMWindow>(GetExecutionContext());
  LocalFrame* frame = window ? window->GetFrame() : nullptr;
  // DeclarativePerformanceObserver only observes outermost main frames.
  if (!frame || !frame->IsOutermostMainFrame()) {
    return;
  }
  // Defer navigation snapshots while prerendering: Mojo binding is deferred
  // until activation, so queuing a pre-activation snapshot (`activationStart`
  // == 0) would race against `OnPrerenderActivation()` and waste work on
  // discarded prerenders. Activation flushes a fresh snapshot immediately.
  if (window->document()->IsPrerendering()) {
    return;
  }
  if (!observes_declarative_navigation_timing_.has_value()) {
    DocumentLoader* loader = window->document()->Loader();
    if (!loader) {
      return;
    }
    // Unlike marks/LCP (which only fire when scripted or painted), a
    // `navigation` entry exists for every navigation; gate up front so
    // non-observing pages perform zero timer wakeups, serializations, or IPCs.
    static const base::NoDestructor<AtomicString> kPerformanceObserverHeader(
        AtomicString::FromLiteral<"Performance-Observer">());
    const AtomicString& header =
        loader->GetResponse().HttpHeaderField(*kPerformanceObserverHeader);
    observes_declarative_navigation_timing_ =
        !header.empty() &&
        DoesDeclarativePerformanceObserverHeaderObserveNavigation(header);
  }
  if (!*observes_declarative_navigation_timing_) {
    return;
  }

  EnsureDeclarativePerformanceObserverReporter().MarkNavigationTimingDirty(
      flush_immediately);
}

// static
void Performance::NotifyDeclarativeNavigationTimingChanged(
    LocalFrame* frame,
    bool flush_immediately) {
  if (!frame || !frame->IsOutermostMainFrame()) {
    return;
  }
  LocalDOMWindow* window = frame->DomWindow();
  // Check the feature before `DOMWindowPerformance::performance(*window)` so
  // disabled documents do not lazily instantiate `WindowPerformance`.
  if (!window ||
      !RuntimeEnabledFeatures::DeclarativePerformanceObserverEnabled(window)) {
    return;
  }
  DOMWindowPerformance::performance(*window)
      ->NotifyDeclarativeNavigationTimingChanged(flush_immediately);
}

bool Performance::IsContainerTimingBufferFull() const {
  return container_timing_buffer_.size() >= container_timing_buffer_max_size_;
}

bool Performance::IsElementTimingBufferFull() const {
  return element_timing_buffer_.size() >= element_timing_buffer_max_size_;
}

bool Performance::IsEventTimingBufferFull() const {
  return event_timing_buffer_.size() >= event_timing_buffer_max_size_;
}

bool Performance::IsLongAnimationFrameBufferFull() const {
  return long_animation_frame_buffer_.size() >=
         kDefaultLongAnimationFrameBufferSize;
}

void Performance::CopySecondaryBuffer() {
  // https://w3c.github.io/resource-timing/#dfn-copy-secondary-buffer
  while (!resource_timing_secondary_buffer_.empty() &&
         CanAddResourceTimingEntry()) {
    PerformanceEntry* entry = resource_timing_secondary_buffer_.front();
    DCHECK(entry);
    resource_timing_secondary_buffer_.pop_front();
    resource_timing_buffer_.push_back(entry);
  }
}

void Performance::FireResourceTimingBufferFull(TimerBase*) {
  // https://w3c.github.io/resource-timing/#dfn-fire-a-buffer-full-event
  while (!resource_timing_secondary_buffer_.empty()) {
    int excess_entries_before = resource_timing_secondary_buffer_.size();
    if (!CanAddResourceTimingEntry()) {
      DispatchEvent(
          *Event::Create(event_type_names::kResourcetimingbufferfull));
    }
    CopySecondaryBuffer();
    int excess_entries_after = resource_timing_secondary_buffer_.size();
    if (excess_entries_after >= excess_entries_before) {
      resource_timing_secondary_buffer_.clear();
      break;
    }
  }
  resource_timing_buffer_full_event_pending_ = false;
}

void Performance::AddToContainerTimingBuffer(
    PerformanceContainerTiming& entry) {
  if (!IsContainerTimingBufferFull()) {
    InsertEntryIntoSortedBuffer(container_timing_buffer_, entry);
  } else {
    ++(dropped_entries_count_map_.find(PerformanceEntry::kContainer)->value);
  }
}

void Performance::AddToElementTimingBuffer(PerformanceElementTiming& entry) {
  if (!IsElementTimingBufferFull()) {
    InsertEntryIntoSortedBuffer(element_timing_buffer_, entry);
  } else {
    ++(dropped_entries_count_map_.find(PerformanceEntry::kElement)->value);
  }
}

bool Performance::IsScrollTimingBufferFull() const {
  return scroll_timing_buffer_.size() >= scroll_timing_buffer_max_size_;
}

void Performance::AddToScrollTimingBuffer(PerformanceScrollTiming& entry) {
  if (!IsScrollTimingBufferFull()) {
    InsertEntryIntoSortedBuffer(scroll_timing_buffer_, entry);
  } else {
    ++(dropped_entries_count_map_.find(PerformanceEntry::kScroll)->value);
  }
}

void Performance::AddToEventTimingBuffer(PerformanceEventTiming& entry) {
  if (!IsEventTimingBufferFull()) {
    InsertEntryIntoSortedBuffer(event_timing_buffer_, entry);
  } else {
    ++(dropped_entries_count_map_.find(PerformanceEntry::kEvent)->value);
  }
}

void Performance::AddToLayoutShiftBuffer(LayoutShift& entry) {
  probe::PerformanceEntryAdded(GetExecutionContext(), &entry);
  if (layout_shift_buffer_.size() < kDefaultLayoutShiftBufferSize) {
    InsertEntryIntoSortedBuffer(layout_shift_buffer_, entry);
  } else {
    ++(dropped_entries_count_map_.find(PerformanceEntry::kLayoutShift)->value);
  }
}

void Performance::AddLargestContentfulPaint(LargestContentfulPaint* entry) {
  probe::PerformanceEntryAdded(GetExecutionContext(), entry);
  if (largest_contentful_paint_buffer_.size() <
      kDefaultLargestContenfulPaintSize) {
    InsertEntryIntoSortedBuffer(largest_contentful_paint_buffer_, *entry);
  } else {
    ++(dropped_entries_count_map_
           .find(PerformanceEntry::kLargestContentfulPaint)
           ->value);
  }

  if (CanReportDeclarativePerformanceEntries()) {
    auto lcp_mojom_entry = mojom::blink::DeclarativePerformanceEntry::NewLcp(
        mojom::blink::DeclarativeLargestContentfulPaint::New(
            base::Milliseconds(entry->startTime()), entry->size(),
            base::Milliseconds(entry->renderTime()),
            base::Milliseconds(entry->loadTime()), entry->id(), entry->url(),
            entry->element() ? entry->element()->tagName() : String()));
    EnsureDeclarativePerformanceObserverReporter().BufferEntry(
        std::move(lcp_mojom_entry));
  }
}

void Performance::AddInteractionContentfulPaint(
    InteractionContentfulPaint* entry) {
  probe::PerformanceEntryAdded(GetExecutionContext(), entry);
  if (interaction_contentful_paint_buffer_.size() <
      kDefaultInteractionContenfulPaintSize) {
    InsertEntryIntoSortedBuffer(interaction_contentful_paint_buffer_, *entry);
  } else {
    ++(dropped_entries_count_map_
           .find(PerformanceEntry::kInteractionContentfulPaint)
           ->value);
  }
}

void Performance::AddSoftNavigationToPerformanceTimeline(
    PerformanceSoftNavigation* entry) {
  probe::PerformanceEntryAdded(GetExecutionContext(), entry);
  if (soft_navigation_buffer_.size() < kDefaultSoftNavigationBufferSize) {
    InsertEntryIntoSortedBuffer(soft_navigation_buffer_, *entry);
  } else {
    ++(dropped_entries_count_map_.find(PerformanceEntry::kSoftNavigation)
           ->value);
  }
}

bool Performance::CanAddResourceTimingEntry() {
  // https://w3c.github.io/resource-timing/#dfn-can-add-resource-timing-entry
  return resource_timing_buffer_.size() < resource_timing_buffer_size_limit_;
}

void Performance::AddLongTaskTiming(base::TimeTicks start_time,
                                    base::TimeTicks end_time,
                                    const AtomicString& name,
                                    const AtomicString& container_type,
                                    const AtomicString& container_src,
                                    const AtomicString& container_id,
                                    const AtomicString& container_name) {
  double dom_high_res_start_time =
      MonotonicTimeToDOMHighResTimeStamp(start_time);

  ExecutionContext* execution_context = GetExecutionContext();
  auto* entry = MakeGarbageCollected<PerformanceLongTaskTiming>(
      dom_high_res_start_time,
      // Convert the delta between start and end times to an int to reduce the
      // granularity of the duration to 1 ms.
      static_cast<int>(MonotonicTimeToDOMHighResTimeStamp(end_time) -
                       dom_high_res_start_time),
      name, container_type, container_src, container_id, container_name,
      DynamicTo<LocalDOMWindow>(execution_context),
      NavigationId().web_exposed_id);
  if (longtask_buffer_.size() < kDefaultLongTaskBufferSize) {
    InsertEntryIntoSortedBuffer(longtask_buffer_, *entry);
  } else {
    ++(dropped_entries_count_map_.find(PerformanceEntry::kLongTask)->value);
    UseCounter::Count(execution_context, WebFeature::kLongTaskBufferFull);
  }
  if ((++long_task_counter_ % kLongTaskUkmSampleInterval) == 0) {
    RecordLongTaskUkm(execution_context,
                      base::Milliseconds(dom_high_res_start_time),
                      end_time - start_time);
  }
  NotifyObserversOfEntry(*entry);
}

void Performance::AddBackForwardCacheRestoration(
    base::TimeTicks start_time,
    base::TimeTicks pageshow_start_time,
    base::TimeTicks pageshow_end_time) {
  auto* entry = MakeGarbageCollected<BackForwardCacheRestoration>(
      MonotonicTimeToDOMHighResTimeStamp(start_time),
      MonotonicTimeToDOMHighResTimeStamp(pageshow_start_time),
      MonotonicTimeToDOMHighResTimeStamp(pageshow_end_time),
      DynamicTo<LocalDOMWindow>(GetExecutionContext()),
      NavigationId().web_exposed_id);
  if (back_forward_cache_restoration_buffer_.size() <
      back_forward_cache_restoration_buffer_size_limit_) {
    InsertEntryIntoSortedBuffer(back_forward_cache_restoration_buffer_, *entry);
  } else {
    ++(dropped_entries_count_map_
           .find(PerformanceEntry::kBackForwardCacheRestoration)
           ->value);
  }
  NotifyObserversOfEntry(*entry);
}

UserTiming& Performance::GetUserTiming() {
  if (!user_timing_) {
    user_timing_ = MakeGarbageCollected<UserTiming>(*this);
  }
  return *user_timing_;
}

PerformanceMark* Performance::mark(ScriptState* script_state,
                                   const AtomicString& mark_name,
                                   PerformanceMarkOptions* mark_options,
                                   ExceptionState& exception_state) {
  static const base::NoDestructor<AtomicString> mark_fully_loaded(
      AtomicString::FromLiteral<"mark_fully_loaded">());
  static const base::NoDestructor<AtomicString> mark_fully_visible(
      AtomicString::FromLiteral<"mark_fully_visible">());
  static const base::NoDestructor<AtomicString> mark_interactive(
      AtomicString::FromLiteral<"mark_interactive">());
  static const base::NoDestructor<AtomicString> mark_feature_usage(
      AtomicString::FromLiteral<"mark_feature_usage">());
  static const base::NoDestructor<AtomicString> mark_parser_blocking(
      blink::features::kHTMLParserYieldEventNameForPause.Get().c_str());
  static const base::NoDestructor<AtomicString> mark_parser_restart(
      features::kHTMLParserYieldEventNameForResume.Get().c_str());
  bool has_start_time = mark_options && mark_options->hasStartTime();
  if (has_start_time || (mark_options && mark_options->hasDetail())) {
    UseCounter::Count(GetExecutionContext(), WebFeature::kUserTimingL3);
  }
  PerformanceMark* performance_mark = PerformanceMark::Create(
      script_state, mark_name, mark_options, exception_state);
  if (performance_mark) {
    background_tracing_helper_->MaybeEmitBackgroundTracingPerformanceMarkEvent(
        *performance_mark);
    GetUserTiming().AddMarkToPerformanceTimeline(*performance_mark,
                                                 mark_options);
    if (mark_name == *mark_fully_loaded) {
      if (LocalDOMWindow* window = LocalDOMWindow::From(script_state)) {
        window->GetFrame()
            ->Loader()
            .GetDocumentLoader()
            ->GetTiming()
            .SetUserTimingMarkFullyLoaded(
                base::Milliseconds(performance_mark->startTime()));
      }
    } else if (mark_name == *mark_fully_visible) {
      if (LocalDOMWindow* window = LocalDOMWindow::From(script_state)) {
        window->GetFrame()
            ->Loader()
            .GetDocumentLoader()
            ->GetTiming()
            .SetUserTimingMarkFullyVisible(
                base::Milliseconds(performance_mark->startTime()));
      }
    } else if (mark_name == *mark_interactive) {
      if (LocalDOMWindow* window = LocalDOMWindow::From(script_state)) {
        window->GetFrame()
            ->Loader()
            .GetDocumentLoader()
            ->GetTiming()
            .SetUserTimingMarkInteractive(
                base::Milliseconds(performance_mark->startTime()));
      }
    } else if (mark_name == *mark_feature_usage && mark_options->hasDetail()) {
      if (RuntimeEnabledFeatures::PerformanceMarkFeatureUsageEnabled()) {
        ProcessUserFeatureMark(mark_options);
      }
    } else {
      if (LocalDOMWindow* window = LocalDOMWindow::From(script_state)) {
        if (window->GetFrame() && window->GetFrame()->IsOutermostMainFrame()) {
          window->GetFrame()
              ->Loader()
              .GetDocumentLoader()
              ->GetTiming()
              .NotifyCustomUserTimingMarkAdded(
                  mark_name, base::Milliseconds(performance_mark->startTime()));
        }
      }
    }

    if (CanReportDeclarativePerformanceEntries()) {
      std::optional<base::Value> detail_value;
      if (mark_options && mark_options->hasDetail()) {
        ScriptValue detail = mark_options->detail();
        if (!detail.IsEmpty() && !detail.V8Value()->IsNullOrUndefined()) {
          v8::Local<v8::Context> context = script_state->GetContext();
          std::unique_ptr<WebV8ValueConverter> converter =
              Platform::Current()->CreateWebV8ValueConverter();
          if (std::unique_ptr<base::Value> new_value =
                  converter->FromV8Value(detail.V8Value(), context)) {
            detail_value = std::move(*new_value);
          }
        }
      }
      auto entry = mojom::blink::DeclarativePerformanceEntry::NewMark(
          mojom::blink::DeclarativePerformanceMark::New(
              mark_name, base::Milliseconds(performance_mark->startTime()),
              std::move(detail_value)));
      EnsureDeclarativePerformanceObserverReporter().BufferEntry(
          std::move(entry));
    }

    if (RuntimeEnabledFeatures::HTMLParserYieldByUserTimingEnabled() &&
        !mark_parser_blocking->empty() && !mark_parser_restart->empty()) {
      DCHECK_NE(*mark_parser_blocking, "");
      DCHECK_NE(*mark_parser_restart, "");
      static const size_t timeout =
          blink::features::kHTMLParserYieldTimeoutInMs.Get();
      LocalDOMWindow* window = LocalDOMWindow::From(script_state);
      if (window && window->GetFrame() &&
          window->GetFrame()->IsOutermostMainFrame()) {
        Document* document = window->GetFrame()->GetDocument();
        if (mark_name == *mark_parser_blocking) {
          base::UmaHistogramBoolean(
              kParserPausingCalledAfterResumimg,
              parser_yield_state_ == ParserYieldState::kResumed);
          if (parser_yield_state_ == ParserYieldState::kInitial) {
            parser_yield_state_ = ParserYieldState::kPaused;
            document->NotifyParserPauseByUserTiming();
            // Schedule a timeout based resume event here since pausing the
            // parser can be a potential footgun. It's not guaranteed that the
            // parser resume mark is called after the parser pause mark.
            //
            // If the resuming task is already scheduled, cancels and reschedule
            // it.
            CHECK(!parser_yield_task_handle_.IsActive());
            parser_yield_task_handle_ = PostDelayedCancellableTask(
                *document->GetTaskRunner(TaskType::kInternalLoading), FROM_HERE,
                BindOnce(&NotifyParserResume, WrapPersistent(document), false),
                base::Milliseconds(timeout));
          }
        } else if (mark_name == *mark_parser_restart) {
          base::UmaHistogramBoolean(
              kParserResumingCalledBeforePausing,
              parser_yield_state_ != ParserYieldState::kPaused);
          parser_yield_state_ = ParserYieldState::kResumed;
          // If the parser is paused, resume it. This has to be called as a
          // new task to ensure that the script is not running to resume the
          // parser.
          document->GetTaskRunner(TaskType::kInternalLoading)
              ->PostTask(FROM_HERE, BindOnce(&NotifyParserResume,
                                             WrapPersistent(document), true));
          parser_yield_task_handle_.Cancel();
        }
      }
    }

    NotifyObserversOfEntry(*performance_mark);
  }
  return performance_mark;
}

void Performance::ProcessUserFeatureMark(
    const PerformanceMarkOptions* mark_options) {
  const ExecutionContext* exec_context = GetExecutionContext();
  if (!exec_context) {
    return;
  }

  const ScriptValue& detail = mark_options->detail();
  if (!detail.IsObject()) {
    return;
  }

  v8::Isolate* isolate = GetExecutionContext()->GetIsolate();
  v8::Local<v8::Context> current_context = isolate->GetCurrentContext();
  v8::Local<v8::Object> object;
  if (!detail.V8Value()->ToObject(current_context).ToLocal(&object)) {
    return;
  }

  v8::Local<v8::Value> user_feature_name_val;
  if (!object->Get(current_context, V8AtomicString(isolate, "feature"))
           .ToLocal(&user_feature_name_val) ||
      user_feature_name_val->IsUndefined()) {
    return;
  }

  v8::Local<v8::String> user_feature_name;
  if (!user_feature_name_val->ToString(current_context)
           .ToLocal(&user_feature_name)) {
    return;
  }

  String blink_user_feature_name =
      ToBlinkString<String>(isolate, user_feature_name, kDoNotExternalize);

  // Check if the user feature name is mapped to an allowed WebFeature.
  auto maybe_web_feature =
      PerformanceMark::GetWebFeatureForUserFeatureName(blink_user_feature_name);
  if (!maybe_web_feature.has_value()) {
    // We have no matching WebFeature translation yet, skip.
    return;
  }

  // Tick the corresponding use counter.
  UseCounter::Count(GetExecutionContext(), maybe_web_feature.value());
}

void Performance::clearMarks(const AtomicString& mark_name) {
  GetUserTiming().ClearMarks(mark_name);
}

PerformanceMeasure* Performance::measure(ScriptState* script_state,
                                         const AtomicString& measure_name,
                                         ExceptionState& exception_state) {
  // When |startOrOptions| is not provided, it's assumed to be an empty
  // dictionary.
  return MeasureInternal(script_state, measure_name, nullptr, String(),
                         exception_state);
}

PerformanceMeasure* Performance::measure(
    ScriptState* script_state,
    const AtomicString& measure_name,
    const V8UnionPerformanceMeasureOptionsOrString* start_or_options,
    ExceptionState& exception_state) {
  return MeasureInternal(script_state, measure_name, start_or_options, String(),
                         exception_state);
}

PerformanceMeasure* Performance::measure(
    ScriptState* script_state,
    const AtomicString& measure_name,
    const V8UnionPerformanceMeasureOptionsOrString* start_or_options,
    const String& end,
    ExceptionState& exception_state) {
  return MeasureInternal(script_state, measure_name, start_or_options, end,
                         exception_state);
}

// |MeasureInternal| exists to unify the arguments from different
// `performance.measure()` overloads into a consistent form, then delegate to
// |MeasureWithDetail|.
//
// |start_or_options| is either a String or a dictionary of options. When it's
// a String, it represents a starting performance mark. When it's a dictionary,
// the allowed fields are 'start', 'duration', 'end' and 'detail'. However,
// there are some combinations of fields and parameters which must raise
// errors. Specifically, the spec (https://https://w3c.github.io/user-timing/)
// requires errors to thrown in the following cases:
//  - If |start_or_options| is a dictionary and 'end_mark' is passed.
//  - If an options dictionary contains neither a 'start' nor an 'end' field.
//  - If an options dictionary contains all of 'start', 'duration' and 'end'.
//
// |end_mark| will be a null string unless the `performance.measure()` overload
// specified an end mark.
PerformanceMeasure* Performance::MeasureInternal(
    ScriptState* script_state,
    const AtomicString& measure_name,
    const V8UnionPerformanceMeasureOptionsOrString* start_or_options,
    const String& end_mark,
    ExceptionState& exception_state) {
  // An empty option is treated with no difference as null, undefined.
  if (start_or_options && start_or_options->IsPerformanceMeasureOptions() &&
      !IsMeasureOptionsEmpty(
          *start_or_options->GetAsPerformanceMeasureOptions())) {
    UseCounter::Count(GetExecutionContext(), WebFeature::kUserTimingL3);
    // measure("name", { start, end }, *)
    if (!end_mark.IsNull()) {
      exception_state.ThrowTypeError(
          "If a non-empty PerformanceMeasureOptions object was passed, "
          "|end_mark| must not be passed.");
      return nullptr;
    }
    const PerformanceMeasureOptions* options =
        start_or_options->GetAsPerformanceMeasureOptions();
    if (!options->hasStart() && !options->hasEnd()) {
      exception_state.ThrowTypeError(
          "If a non-empty PerformanceMeasureOptions object was passed, at "
          "least one of its 'start' or 'end' properties must be present.");
      return nullptr;
    }

    if (options->hasStart() && options->hasDuration() && options->hasEnd()) {
      exception_state.ThrowTypeError(
          "If a non-empty PerformanceMeasureOptions object was passed, it "
          "must not have all of its 'start', 'duration', and 'end' "
          "properties defined");
      return nullptr;
    }

    V8UnionDoubleOrString* start = options->getStartOr(nullptr);
    std::optional<double> duration;
    if (options->hasDuration()) {
      duration = options->duration();
    }
    V8UnionDoubleOrString* end = options->getEndOr(nullptr);

    return MeasureWithDetail(
        script_state, measure_name, start, duration, end,
        options->hasDetail() ? options->detail() : ScriptValue(),
        exception_state);
  }

  // measure("name", "mark1", *)
  V8UnionDoubleOrString* start = nullptr;
  if (start_or_options && start_or_options->IsString()) {
    start = MakeGarbageCollected<V8UnionDoubleOrString>(
        start_or_options->GetAsString());
  }
  // We let |end_mark| behave the same whether it's empty, undefined or null
  // in JS, as long as |end_mark| is null in C++.
  V8UnionDoubleOrString* end = nullptr;
  if (!end_mark.IsNull()) {
    end = MakeGarbageCollected<V8UnionDoubleOrString>(end_mark);
  }
  return MeasureWithDetail(script_state, measure_name, start,
                           /* duration = */ std::nullopt, end, ScriptValue(),
                           exception_state);
}

PerformanceMeasure* Performance::MeasureWithDetail(
    ScriptState* script_state,
    const AtomicString& measure_name,
    const V8UnionDoubleOrString* start,
    const std::optional<double>& duration,
    const V8UnionDoubleOrString* end,
    const ScriptValue& detail,
    ExceptionState& exception_state) {
  PerformanceMeasure* performance_measure = GetUserTiming().Measure(
      script_state, measure_name, start, duration, end, detail, exception_state,
      LocalDOMWindow::From(script_state), NavigationId().web_exposed_id);
  if (performance_measure) {
    NotifyObserversOfEntry(*performance_measure);
  }
  return performance_measure;
}

void Performance::clearMeasures(const AtomicString& measure_name) {
  GetUserTiming().ClearMeasures(measure_name);
}

void Performance::markConditional(ScriptState* script_state,
                                  const AtomicString& mark_name) {}

void Performance::measureConditional(ScriptState* script_state,
                                     const AtomicString& measure_name,
                                     const AtomicString& start_mark,
                                     const AtomicString& end_mark) {}

void Performance::RegisterPerformanceObserver(PerformanceObserver& observer) {
  observer_filter_options_ |= observer.FilterOptions();
  observers_.insert(&observer);
}

void Performance::UnregisterPerformanceObserver(
    PerformanceObserver& old_observer) {
  observers_.erase(&old_observer);
  UpdatePerformanceObserverFilterOptions();
}

void Performance::UpdatePerformanceObserverFilterOptions() {
  observer_filter_options_ = PerformanceEntry::kInvalid;
  for (const auto& observer : observers_) {
    observer_filter_options_ |= observer->FilterOptions();
  }
}

void Performance::NotifyObserversOfEntry(PerformanceEntry& entry) const {
  CHECK(entry.IsReadyForReporting());
  auto entry_type =
      static_cast<PerformanceEntry::EntryType>(entry.EntryTypeEnum());
  if (const auto* counters =
          PerformanceEntry::GetUseCountersForType(entry_type)) {
    UseCounter::Count(GetExecutionContext(), counters->emitted);
  }
  if (!HasObserverFor(entry_type)) {
    return;
  }
  for (auto& observer : observers_) {
    if (observer->FilterOptions() & entry.EntryTypeEnum() &&
        observer->CanObserve(entry)) {
      observer->EnqueuePerformanceEntry(entry);
    }
  }
}

bool Performance::HasObserverFor(
    PerformanceEntry::EntryType filter_type) const {
  return observer_filter_options_ & filter_type;
}

void Performance::ActivateObserver(PerformanceObserver& observer) {
  if (active_observers_.empty()) {
    deliver_observations_timer_.StartOneShot(base::TimeDelta(), FROM_HERE);
  }

  // erase() is a no-op when the observer isn't present, so no guard is needed.
  suspended_observers_.erase(&observer);
  active_observers_.insert(&observer);
}

void Performance::SuspendObserver(PerformanceObserver& observer) {
  if (suspended_observers_.Contains(&observer)) {
    return;
  }
  auto it = active_observers_.find(&observer);
  if (it == active_observers_.end()) {
    return;
  }
  active_observers_.erase(it);
  suspended_observers_.insert(&observer);
}

void Performance::DeliverObservationsTimerFired(TimerBase*) {
  decltype(active_observers_) observers;
  active_observers_.Swap(observers);
  for (const auto& observer : observers) {
    observer->Deliver(observer->RequiresDroppedEntries()
                          ? std::optional<int>(GetDroppedEntriesForTypes(
                                observer->FilterOptions()))
                          : std::nullopt);
  }
}

int Performance::GetDroppedEntriesForTypes(PerformanceEntryTypeMask types) {
  int dropped_count = 0;
  for (const auto type : kDroppableEntryTypes) {
    if (types & type) {
      dropped_count += dropped_entries_count_map_.at(type);
    }
  }
  return dropped_count;
}

// static
DOMHighResTimeStamp Performance::ClampTimeResolution(
    base::TimeDelta time,
    bool cross_origin_isolated_capability) {
  return ClampTimeResolutionToTimeDelta(time, cross_origin_isolated_capability)
      .InMillisecondsF();
}

// static
base::TimeDelta Performance::ClampTimeResolutionToTimeDelta(
    base::TimeDelta time,
    bool cross_origin_isolated_capability) {
  static TimeClamper clamper;
  return clamper.ClampTimeResolution(time, cross_origin_isolated_capability);
}

// static
DOMHighResTimeStamp Performance::MonotonicTimeToDOMHighResTimeStamp(
    base::TimeTicks time_origin,
    base::TimeTicks monotonic_time,
    bool allow_negative_value,
    bool cross_origin_isolated_capability) {
  // Avoid exposing raw platform timestamps.
  if (monotonic_time.is_null() || time_origin.is_null()) {
    return 0.0;
  }

  DOMHighResTimeStamp clamped_time =
      ClampTimeResolution(monotonic_time.since_origin(),
                          cross_origin_isolated_capability) -
      ClampTimeResolution(time_origin.since_origin(),
                          cross_origin_isolated_capability);
  if (clamped_time < 0 && !allow_negative_value) {
    return 0.0;
  }
  return clamped_time;
}

DOMHighResTimeStamp Performance::MonotonicTimeToDOMHighResTimeStamp(
    base::TimeTicks monotonic_time) const {
  return MonotonicTimeToDOMHighResTimeStamp(time_origin_, monotonic_time,
                                            false /* allow_negative_value */,
                                            cross_origin_isolated_capability_);
}

DOMHighResTimeStamp Performance::now() const {
  return MonotonicTimeToDOMHighResTimeStamp(base::TimeTicks::Now());
}

// static
bool Performance::CanExposeNode(Node* node, const DOMWindow* source) {
  if (!node || !node->isConnected() || node->IsInShadowTree() ||
      node->IsPseudoElement()) {
    return false;
  }

  // Do not expose |node| when the document is not 'fully active', or when
  // |node| does not belong to the source window's active document.
  const Document& document = node->GetDocument();
  if (!document.IsActive() || !document.GetFrame() ||
      document.domWindow() != source) {
    return false;
  }

  return true;
}

void Performance::AddPaintTiming(PerformancePaintTiming::PaintType type,
                                 const DOMPaintTimingInfo& paint_timing_info) {
  PerformancePaintTiming* entry = MakeGarbageCollected<PerformancePaintTiming>(
      type, paint_timing_info, DynamicTo<LocalDOMWindow>(GetExecutionContext()),
      NavigationId().web_exposed_id);
  switch (type) {
    case PerformancePaintTiming::PaintType::kFirstPaint:
      CHECK(!first_paint_timing_, base::NotFatalUntil::M162);
      first_paint_timing_ = entry;
      break;
    case PerformancePaintTiming::PaintType::kFirstContentfulPaint:
      CHECK(!first_contentful_paint_timing_, base::NotFatalUntil::M162);
      first_contentful_paint_timing_ = entry;
      break;
  }
  NotifyObserversOfEntry(*entry);
}

ScriptObject Performance::toJSONForBinding(ScriptState* script_state) const {
  V8ObjectBuilder result(script_state);
  BuildJSONValue(result);
  return result.ToScriptObject();
}

void Performance::BuildJSONValue(V8ObjectBuilder& builder) const {
  builder.AddNumber("timeOrigin", timeOrigin());
  // |memory| is not part of the spec, omitted.
}

// Insert entry in PerformanceEntryVector while maintaining sorted order (via
// Bubble Sort). We assume that the order of insertion roughly corresponds to
// the order of the StartTime, hence the sort beginning from the tail-end.
void Performance::InsertEntryIntoSortedBuffer(PerformanceEntryVector& entries,
                                              PerformanceEntry& entry) {
  CHECK(entry.IsReadyForReporting());
  entries.push_back(&entry);

  if (entries.size() > 1) {
    // Bubble Sort from tail.
    int left = entries.size() - 2;
    while (left >= 0 &&
           entries[left]->startTime() > entries[left + 1]->startTime()) {
      SwapEntries(entries, left, left + 1);
      left--;
    }
  }

  return;
}

void Performance::Trace(Visitor* visitor) const {
  visitor->Trace(resource_timing_buffer_);
  visitor->Trace(resource_timing_secondary_buffer_);
  visitor->Trace(container_timing_buffer_);
  visitor->Trace(element_timing_buffer_);
  visitor->Trace(scroll_timing_buffer_);
  visitor->Trace(event_timing_buffer_);
  visitor->Trace(layout_shift_buffer_);
  visitor->Trace(largest_contentful_paint_buffer_);
  visitor->Trace(interaction_contentful_paint_buffer_);
  visitor->Trace(longtask_buffer_);
  visitor->Trace(visibility_state_buffer_);
  visitor->Trace(back_forward_cache_restoration_buffer_);
  visitor->Trace(soft_navigation_buffer_);
  visitor->Trace(long_animation_frame_buffer_);
  visitor->Trace(navigation_timing_);
  visitor->Trace(user_timing_);
  visitor->Trace(first_paint_timing_);
  visitor->Trace(first_contentful_paint_timing_);
  visitor->Trace(first_input_timing_);
  visitor->Trace(observers_);
  visitor->Trace(active_observers_);
  visitor->Trace(suspended_observers_);
  visitor->Trace(deliver_observations_timer_);
  visitor->Trace(resource_timing_buffer_full_timer_);
  visitor->Trace(background_tracing_helper_);
  visitor->Trace(declarative_performance_observer_reporter_);
  EventTarget::Trace(visitor);
}

namespace {
class UserEntryPoint : public ScriptFunction {
 public:
  UserEntryPoint(V8Function* callback,
                 ScriptValue this_arg,
                 const HeapVector<ScriptValue>& args)
      : callback_(callback), this_arg_(this_arg), bound_args_(args) {}
  void CallRaw(
      ScriptState* script_state,
      const v8::FunctionCallbackInfo<v8::Value>& callback_info) override {
    static size_t call_index = 0;
    v8::Isolate* isolate = script_state->GetIsolate();
    probe::UserEntryPoint probe_scope(ExecutionContext::From(script_state),
                                      callback_->CallbackObject(),
                                      ++call_index);

    int length = callback_info.Length();
    HeapVector<ScriptValue> args(bound_args_);
    args.reserve(length + bound_args_.size());
    for (int i = 0; i < length; ++i) {
      args.push_back(ScriptValue(isolate, callback_info[i]));
    }

    callback_info.GetReturnValue().Set(
        callback_
            ->Invoke(
                bindings::V8ValueOrScriptWrappableAdapter(this_arg_.V8Value()),
                args)
            .FromMaybe(ScriptValue())
            .V8Value());
  }

  void Trace(Visitor* visitor) const override {
    ScriptFunction::Trace(visitor);
    visitor->Trace(callback_);
    visitor->Trace(this_arg_);
    visitor->Trace(bound_args_);
  }

 private:
  Member<V8Function> callback_;
  ScriptValue this_arg_;
  HeapVector<ScriptValue> bound_args_;
};

}  // namespace

V8Function* Performance::bind(V8Function* inner_function,
                              const ScriptValue this_arg,
                              const HeapVector<ScriptValue>& bound_args) {
  return V8Function::Create(
      MakeGarbageCollected<UserEntryPoint>(inner_function, this_arg, bound_args)
          ->ToV8Function(inner_function->CallbackRelevantScriptState()));
}

bool Performance::CanReportDeclarativePerformanceEntries() const {
  ExecutionContext* context = GetExecutionContext();
  return context &&
         RuntimeEnabledFeatures::DeclarativePerformanceObserverEnabled(
             context) &&
         (!declarative_performance_observer_reporter_ ||
          !declarative_performance_observer_reporter_->IsDisposed());
}

Performance::DeclarativePerformanceObserverReporter&
Performance::EnsureDeclarativePerformanceObserverReporter() {
  if (!declarative_performance_observer_reporter_) {
    declarative_performance_observer_reporter_ =
        MakeGarbageCollected<DeclarativePerformanceObserverReporter>(
            this, task_runner_, GetExecutionContext());
  }
  return *declarative_performance_observer_reporter_;
}

void Performance::FlushPerformanceEntries() {
  if (declarative_performance_observer_reporter_) {
    declarative_performance_observer_reporter_->Flush();
  }
}

void Performance::ResetTimeOriginForTesting(base::TimeTicks time_origin) {
  time_origin_ = time_origin;
}

void Performance::ClearForWindowReuse() {
  first_paint_timing_ = nullptr;
  first_contentful_paint_timing_ = nullptr;
  largest_contentful_paint_buffer_.clear();
  first_input_timing_ = nullptr;
  navigation_timing_ = nullptr;
  scroll_timing_buffer_.clear();
  observes_declarative_navigation_timing_.reset();
  if (declarative_performance_observer_reporter_) {
    declarative_performance_observer_reporter_->Dispose();
    declarative_performance_observer_reporter_ = nullptr;
  }
}

}  // namespace blink
