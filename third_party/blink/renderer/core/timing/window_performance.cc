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

#include "third_party/blink/renderer/core/timing/window_performance.h"

#include <algorithm>
#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/mojom/load_timing_info.mojom-blink.h"
#include "third_party/blink/public/common/frame/frame_owner_element_type.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom-blink.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_cross_origin_mode.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_object_builder.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_preconnect_data.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_preload_data.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_speculation_data.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_speculation_eagerness_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_speculation_navigation_data.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_speculation_navigation_type.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_high_res_time_stamp.h"
#include "third_party/blink/renderer/core/dom/qualified_name.h"
#include "third_party/blink/renderer/core/frame/dom_window.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/lcp_critical_path_predictor/lcp_critical_path_predictor.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/page_hidden_state.h"
#include "third_party/blink/renderer/core/performance_entry_names.h"
#include "third_party/blink/renderer/core/speculation_rules/document_speculation_rules.h"
#include "third_party/blink/renderer/core/speculation_rules/speculation_candidate.h"
#include "third_party/blink/renderer/core/timing/animation_frame_timing_info.h"
#include "third_party/blink/renderer/core/timing/cross_origin_mode_converter.h"
#include "third_party/blink/renderer/core/timing/event_timing/event_timing.h"
#include "third_party/blink/renderer/core/timing/global_performance.h"
#include "third_party/blink/renderer/core/timing/interaction_contentful_paint.h"
#include "third_party/blink/renderer/core/timing/largest_contentful_paint.h"
#include "third_party/blink/renderer/core/timing/layout_shift.h"
#include "third_party/blink/renderer/core/timing/performance_container_timing.h"
#include "third_party/blink/renderer/core/timing/performance_element_timing.h"
#include "third_party/blink/renderer/core/timing/performance_entry.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/core/timing/performance_long_animation_frame_timing.h"
#include "third_party/blink/renderer/core/timing/performance_mark_conditional.h"
#include "third_party/blink/renderer/core/timing/performance_navigation_timing.h"
#include "third_party/blink/renderer/core/timing/performance_observer.h"
#include "third_party/blink/renderer/core/timing/performance_paint_timing.h"
#include "third_party/blink/renderer/core/timing/performance_scroll_timing.h"
#include "third_party/blink/renderer/core/timing/performance_soft_navigation.h"
#include "third_party/blink/renderer/core/timing/performance_timing.h"
#include "third_party/blink/renderer/core/timing/performance_timing_for_reporting.h"
#include "third_party/blink/renderer/core/timing/soft_navigation_context.h"
#include "third_party/blink/renderer/core/timing/soft_navigation_heuristics.h"
#include "third_party/blink/renderer/core/timing/visibility_state_entry.h"
#include "third_party/blink/renderer/platform/heap/forward.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/cross_origin_attribute_value.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/widget/frame_widget.h"

namespace blink {

static constexpr base::TimeDelta kLongTaskObserverThreshold =
    base::Milliseconds(50);

namespace {

AtomicString GetFrameAttribute(HTMLFrameOwnerElement* frame_owner,
                               const QualifiedName& attr_name) {
  AtomicString attr_value;
  if (frame_owner->hasAttribute(attr_name)) {
    attr_value = frame_owner->getAttribute(attr_name);
  }
  return attr_value;
}

AtomicString GetFrameOwnerType(HTMLFrameOwnerElement* frame_owner) {
  switch (frame_owner->OwnerType()) {
    case FrameOwnerElementType::kNone:
      return performance_entry_names::kWindow;
    case FrameOwnerElementType::kIframe:
      return html_names::kIFrameTag.LocalName();
    case FrameOwnerElementType::kObject:
      return html_names::kObjectTag.LocalName();
    case FrameOwnerElementType::kEmbed:
      return html_names::kEmbedTag.LocalName();
    case FrameOwnerElementType::kFrame:
      return html_names::kFrameTag.LocalName();
    case FrameOwnerElementType::kFencedframe:
      return html_names::kFencedframeTag.LocalName();
    case FrameOwnerElementType::kPersistentwidget:
      return html_names::kPersistentwidgetTag.LocalName();
  }
  NOTREACHED();
}

AtomicString GetFrameSrc(HTMLFrameOwnerElement* frame_owner) {
  switch (frame_owner->OwnerType()) {
    case FrameOwnerElementType::kObject:
      return GetFrameAttribute(frame_owner, html_names::kDataAttr);
    default:
      return GetFrameAttribute(frame_owner, html_names::kSrcAttr);
  }
}

const AtomicString& SelfKeyword() {
  static const base::NoDestructor<AtomicString> kSelfAttribution(
      AtomicString::FromLiteral<"self">());
  return *kSelfAttribution;
}

const AtomicString& SameOriginAncestorKeyword() {
  static const base::NoDestructor<AtomicString> kSameOriginAncestorAttribution(
      AtomicString::FromLiteral<"same-origin-ancestor">());
  return *kSameOriginAncestorAttribution;
}

const AtomicString& SameOriginDescendantKeyword() {
  static const base::NoDestructor<AtomicString>
      kSameOriginDescendantAttribution(
          AtomicString::FromLiteral<"same-origin-descendant">());
  return *kSameOriginDescendantAttribution;
}

const AtomicString& SameOriginKeyword() {
  static const base::NoDestructor<AtomicString> kSameOriginAttribution(
      AtomicString::FromLiteral<"same-origin">());
  return *kSameOriginAttribution;
}

AtomicString SameOriginAttribution(Frame* observer_frame,
                                   Frame* culprit_frame) {
  DCHECK(IsMainThread());
  if (observer_frame == culprit_frame) {
    return SelfKeyword();
  }
  if (observer_frame->Tree().IsDescendantOf(culprit_frame)) {
    return SameOriginAncestorKeyword();
  }
  if (culprit_frame->Tree().IsDescendantOf(observer_frame)) {
    return SameOriginDescendantKeyword();
  }
  return SameOriginKeyword();
}

}  // namespace

constexpr size_t kDefaultVisibilityStateEntrySize = 50;

base::TimeTicks WindowPerformance::GetTimeOrigin(LocalDOMWindow* window) {
  DocumentLoader* loader = window->GetFrame()->Loader().GetDocumentLoader();
  return loader->GetTiming().ReferenceMonotonicTime();
}

WindowPerformance::WindowPerformance(LocalDOMWindow* window)
    : Performance(GetTimeOrigin(window),
                  window->CrossOriginIsolatedCapability(),
                  window->GetTaskRunner(TaskType::kPerformanceTimeline),
                  window),
      ExecutionContextClient(window),
      PageVisibilityObserver(window->GetFrame()->GetPage()),
      event_timing_(MakeGarbageCollected<EventTiming>(this)) {
  DCHECK(window);
  DCHECK(window->GetFrame()->GetPerformanceMonitor());
  if (!RuntimeEnabledFeatures::LongTaskFromLongAnimationFrameEnabled()) {
    window->GetFrame()->GetPerformanceMonitor()->Subscribe(
        PerformanceMonitor::kLongTask, kLongTaskObserverThreshold, this);
  }

  DCHECK(GetPage());
  AddVisibilityStateEntry(GetPage()->IsPageVisible(), base::TimeTicks());
}

WindowPerformance::~WindowPerformance() = default;

ExecutionContext* WindowPerformance::GetExecutionContext() const {
  return ExecutionContextClient::GetExecutionContext();
}

PerformanceTiming* WindowPerformance::timing() const {
  if (!timing_) {
    timing_ = MakeGarbageCollected<PerformanceTiming>(DomWindow());
  }

  return timing_.Get();
}

PerformanceTimingForReporting* WindowPerformance::timingForReporting() const {
  if (!timing_for_reporting_) {
    timing_for_reporting_ =
        MakeGarbageCollected<PerformanceTimingForReporting>(DomWindow());
  }

  return timing_for_reporting_.Get();
}

PerformanceNavigation* WindowPerformance::navigation() const {
  if (!navigation_) {
    navigation_ = MakeGarbageCollected<PerformanceNavigation>(DomWindow());
  }

  return navigation_.Get();
}

MemoryInfo* WindowPerformance::memory(ScriptState* script_state) const {
  // The performance.memory() API has been improved so that we report precise
  // values when the process is locked to a site. The intent (which changed
  // course over time about what changes would be implemented) can be found at
  // https://groups.google.com/a/chromium.org/forum/#!topic/blink-dev/no00RdMnGio,
  // and the relevant bug is https://crbug.com/807651.
  const bool is_locked_to_site = Platform::Current()->IsLockedToSite();
  auto* memory_info = MakeGarbageCollected<MemoryInfo>(
      script_state->GetIsolate(), is_locked_to_site
                                      ? MemoryInfo::Precision::kPrecise
                                      : MemoryInfo::Precision::kBucketized);
  // Record Web Memory UKM.
  const uint64_t kBytesInKB = 1024;
  auto* execution_context = ExecutionContext::From(script_state);
  ukm::builders::PerformanceAPI_Memory_Legacy(execution_context->UkmSourceID())
      .SetJavaScript(memory_info->usedJSHeapSize() / kBytesInKB)
      .Record(execution_context->UkmRecorder());
  if (!is_locked_to_site) {
    UseCounter::Count(
        execution_context,
        WebFeature::kV8Performance_Memory_AttributeGetter_NotLockedToSite);
  }
  return memory_info;
}

namespace {

BASE_FEATURE(kAdjustNavigationalPrefetchTiming,
             base::FEATURE_ENABLED_BY_DEFAULT);

enum class AdjustNavigationalPrefetchTimingBehavior {
  kRemoveLoadTiming,
  kClampToFetchStart,
};

constexpr base::FeatureParam<AdjustNavigationalPrefetchTimingBehavior>::Option
    kAdjustNavigationalPrefetchTimingBehaviorOptions[] = {
        {AdjustNavigationalPrefetchTimingBehavior::kRemoveLoadTiming,
         "remove_load_timing"},
        {AdjustNavigationalPrefetchTimingBehavior::kClampToFetchStart,
         "clamp_to_fetch_start"},
};

constexpr base::FeatureParam<AdjustNavigationalPrefetchTimingBehavior>
    kAdjustNavigationalPrefetchTimingBehavior{
        &kAdjustNavigationalPrefetchTiming,
        "adjust_navigational_prefetch_timing_behavior",
        AdjustNavigationalPrefetchTimingBehavior::kClampToFetchStart,
        &kAdjustNavigationalPrefetchTimingBehaviorOptions};

network::mojom::blink::LoadTimingInfoPtr
AdjustLoadTimingForNavigationalPrefetch(
    const DocumentLoadTiming& document_load_timing,
    network::mojom::blink::LoadTimingInfoPtr timing) {
  if (!base::FeatureList::IsEnabled(kAdjustNavigationalPrefetchTiming)) {
    return timing;
  }

  static const auto behavior = kAdjustNavigationalPrefetchTimingBehavior.Get();
  switch (behavior) {
    case AdjustNavigationalPrefetchTimingBehavior::kRemoveLoadTiming:
      return nullptr;

    case AdjustNavigationalPrefetchTimingBehavior::kClampToFetchStart:
      break;
  }

  // Everything that happened before the fetch start (this is the value that
  // will be exposed as fetchStart on PerformanceNavigationTiming).
  using network::mojom::blink::LoadTimingInfo;
  using network::mojom::blink::LoadTimingInfoConnectTiming;
  const base::TimeTicks min_ticks = document_load_timing.FetchStart();
  auto new_timing = LoadTimingInfo::New();
  new_timing->socket_reused = timing->socket_reused;
  new_timing->socket_log_id = timing->socket_log_id;

  // Copy the basic members of LoadTimingInfo, and clamp them.
  for (base::TimeTicks LoadTimingInfo::* ts :
       {&LoadTimingInfo::request_start, &LoadTimingInfo::send_start,
        &LoadTimingInfo::send_end, &LoadTimingInfo::receive_headers_start,
        &LoadTimingInfo::receive_headers_end,
        &LoadTimingInfo::receive_non_informational_headers_start,
        &LoadTimingInfo::first_early_hints_time}) {
    if (!((*timing).*ts).is_null()) {
      (*new_timing).*ts = std::max((*timing).*ts, min_ticks);
    }
  }

  // If connect timing is available, do the same to it.
  if (auto* connect_timing = timing->connect_timing.get()) {
    new_timing->connect_timing = LoadTimingInfoConnectTiming::New();
    auto& new_connect_timing = *new_timing->connect_timing;
    for (base::TimeTicks LoadTimingInfoConnectTiming::* ts : {
             &LoadTimingInfoConnectTiming::domain_lookup_start,
             &LoadTimingInfoConnectTiming::domain_lookup_end,
             &LoadTimingInfoConnectTiming::connect_start,
             &LoadTimingInfoConnectTiming::connect_end,
             &LoadTimingInfoConnectTiming::ssl_start,
             &LoadTimingInfoConnectTiming::ssl_end,
         }) {
      if (!(connect_timing->*ts).is_null()) {
        new_connect_timing.*ts = std::max(connect_timing->*ts, min_ticks);
      }
    }
  }

  return new_timing;
}

}  // namespace

void WindowPerformance::CreateNavigationTimingInstance(
    mojom::blink::ResourceTimingInfoPtr info) {
  DCHECK(DomWindow());

  // If this is navigational prefetch, it may be necessary to partially redact
  // the timings to avoid exposing when events that occurred during the prefetch
  // happened. Instead, they look like they happened very fast.
  DocumentLoader* loader = DomWindow()->document()->Loader();
  if (loader &&
      loader->GetNavigationDeliveryType() ==
          network::mojom::NavigationDeliveryType::kNavigationalPrefetch &&
      info->timing) {
    info->timing = AdjustLoadTimingForNavigationalPrefetch(
        loader->GetTiming(), std::move(info->timing));
  }

  if (const auto* counters = PerformanceEntry::GetUseCountersForType(
          PerformanceEntry::kNavigation)) {
    UseCounter::Count(GetExecutionContext(), counters->emitted);
  }
  navigation_timing_ = MakeGarbageCollected<PerformanceNavigationTiming>(
      *DomWindow(), std::move(info), time_origin_,
      NavigationId().web_exposed_id);
  NotifyDeclarativeNavigationTimingChanged(/*flush_immediately=*/false);
}

void WindowPerformance::OnBodyLoadFinished(int64_t encoded_body_size,
                                           int64_t decoded_body_size) {
  if (navigation_timing_) {
    navigation_timing_->OnBodyLoadFinished(encoded_body_size,
                                           decoded_body_size);
    NotifyDeclarativeNavigationTimingChanged(/*flush_immediately=*/false);
  }
}

void WindowPerformance::BuildJSONValue(V8ObjectBuilder& builder) const {
  Performance::BuildJSONValue(builder);
  builder.Add("timing", timing());
  builder.Add("navigation", navigation());
}

void WindowPerformance::Trace(Visitor* visitor) const {
  visitor->Trace(event_timing_);
  visitor->Trace(navigation_);
  visitor->Trace(timing_);
  visitor->Trace(timing_for_reporting_);
  Performance::Trace(visitor);
  PerformanceMonitor::Client::Trace(visitor);
  ExecutionContextClient::Trace(visitor);
  PageVisibilityObserver::Trace(visitor);
}

static bool CanAccessOrigin(Frame* frame1, Frame* frame2) {
  const SecurityOrigin* security_origin1 =
      frame1->GetSecurityContext()->GetSecurityOrigin();
  const SecurityOrigin* security_origin2 =
      frame2->GetSecurityContext()->GetSecurityOrigin();
  return security_origin1->CanAccess(security_origin2);
}

/**
 * Report sanitized name based on cross-origin policy.
 * See detailed Security doc here: http://bit.ly/2duD3F7
 */
// static
std::pair<AtomicString, DOMWindow*> WindowPerformance::SanitizedAttribution(
    ExecutionContext* task_context,
    bool has_multiple_contexts,
    LocalFrame* observer_frame) {
  DCHECK(IsMainThread());
  if (has_multiple_contexts) {
    // Unable to attribute, multiple script execution contents were involved.
    static const base::NoDestructor<AtomicString> kAmbiguousAttribution(
        AtomicString::FromLiteral<"multiple-contexts">());
    return std::make_pair(*kAmbiguousAttribution, nullptr);
  }

  LocalDOMWindow* window = DynamicTo<LocalDOMWindow>(task_context);
  if (!window || !window->GetFrame()) {
    // Unable to attribute as no script was involved.
    static const base::NoDestructor<AtomicString> kUnknownAttribution(
        AtomicString::FromLiteral<"unknown">());
    return std::make_pair(*kUnknownAttribution, nullptr);
  }

  // Exactly one culprit location, attribute based on origin boundary.
  Frame* culprit_frame = window->GetFrame();
  DCHECK(culprit_frame);
  if (CanAccessOrigin(observer_frame, culprit_frame)) {
    // From accessible frames or same origin, return culprit location URL.
    return std::make_pair(SameOriginAttribution(observer_frame, culprit_frame),
                          culprit_frame->DomWindow());
  }
  // For cross-origin, if the culprit is the descendant or ancestor of
  // observer then indicate the *closest* cross-origin frame between
  // the observer and the culprit, in the corresponding direction.
  if (culprit_frame->Tree().IsDescendantOf(observer_frame)) {
    // If the culprit is a descendant of the observer, then walk up the tree
    // from culprit to observer, and report the *last* cross-origin (from
    // observer) frame.  If no intermediate cross-origin frame is found, then
    // report the culprit directly.
    Frame* last_cross_origin_frame = culprit_frame;
    for (Frame* frame = culprit_frame; frame != observer_frame;
         frame = frame->Tree().Parent()) {
      if (!CanAccessOrigin(observer_frame, frame)) {
        last_cross_origin_frame = frame;
      }
    }
    static const base::NoDestructor<AtomicString>
        kCrossOriginDescendantAttribution(
            AtomicString::FromLiteral<"cross-origin-descendant">());
    return std::make_pair(*kCrossOriginDescendantAttribution,
                          last_cross_origin_frame->DomWindow());
  }
  if (observer_frame->Tree().IsDescendantOf(culprit_frame)) {
    static const base::NoDestructor<AtomicString>
        kCrossOriginAncestorAttribution(
            AtomicString::FromLiteral<"cross-origin-ancestor">());
    return std::make_pair(*kCrossOriginAncestorAttribution, nullptr);
  }
  static const base::NoDestructor<AtomicString> kCrossOriginAttribution(
      AtomicString::FromLiteral<"cross-origin-unreachable">());
  return std::make_pair(*kCrossOriginAttribution, nullptr);
}

void WindowPerformance::markConditional(ScriptState* script_state,
                                        const AtomicString& mark_name) {
  LocalDOMWindow* window = LocalDOMWindow::From(script_state);
  if (!window || !window->GetFrame() ||
      !window->GetFrame()->GetWidgetForLocalRoot()) {
    return;
  }

  base::TimeTicks start_time = base::TimeTicks::Now();
  window->GetFrame()->GetWidgetForLocalRoot()->MarkConditional(
      mark_name, start_time, window);
}

void WindowPerformance::measureConditional(ScriptState* script_state,
                                           const AtomicString& measure_name,
                                           const AtomicString& start_mark,
                                           const AtomicString& end_mark) {
  LocalDOMWindow* window = LocalDOMWindow::From(script_state);
  if (!window || !window->GetFrame() ||
      !window->GetFrame()->GetWidgetForLocalRoot()) {
    return;
  }

  base::TimeTicks end_time = base::TimeTicks::Now();
  window->GetFrame()->GetWidgetForLocalRoot()->MeasureConditional(
      measure_name, start_mark, end_mark, end_time, window);
}

void WindowPerformance::ReportLongTask(base::TimeTicks start_time,
                                       base::TimeTicks end_time,
                                       ExecutionContext* task_context,
                                       bool has_multiple_contexts) {
  if (!DomWindow() || !DomWindow()->GetFrame()) {
    return;
  }
  LocalFrame* observer_frame = DomWindow()->GetFrame();
  std::pair<AtomicString, DOMWindow*> attribution =
      WindowPerformance::SanitizedAttribution(
          task_context, has_multiple_contexts, observer_frame);
  DOMWindow* culprit_dom_window = attribution.second;
  Frame* culprit_frame =
      culprit_dom_window ? culprit_dom_window->GetFrame() : nullptr;
  HTMLFrameOwnerElement* frame_owner =
      culprit_frame ? culprit_frame->DeprecatedLocalOwner() : nullptr;
  if (!frame_owner ||
      !CanAccessOrigin(observer_frame, frame_owner->GetDocument().GetFrame())) {
    AddLongTaskTiming(start_time, end_time, attribution.first,
                      performance_entry_names::kWindow, g_empty_atom,
                      g_empty_atom, g_empty_atom);
  } else {
    AddLongTaskTiming(start_time, end_time, attribution.first,
                      GetFrameOwnerType(frame_owner), GetFrameSrc(frame_owner),
                      GetFrameAttribute(frame_owner, html_names::kIdAttr),
                      GetFrameAttribute(frame_owner, html_names::kNameAttr));
  }
}

void WindowPerformance::AddEventTiming(PerformanceEventTiming* entry) {
  CHECK(DomWindow());
  // We may not have a Frame any more, e.g. during unload or detachment.
  // But if we can still report to performance timeline, still try to flush
  // event timings for consumers to read.  Window can be re-attached to a frame.
  CHECK(entry && entry->IsReadyForReporting());

  // TODO(crbug.com/546130070): Consider filtering out events < 16ms (the
  // minimum possible observable durationThreshold) before counting
  // kEventTimingEntryEmitted. Note that kEventTimingObserved is counted in
  // PerformanceObserver when an entry passes CanObserve() (or is buffered).
  NotifyObserversOfEntry(*entry);

  // TODO: is 104 a reasonable buffering threshold or should it be
  // relaxed?
  if (entry->duration() >= PerformanceObserver::kDefaultDurationThreshold) {
    AddToEventTimingBuffer(*entry);
  }
}

void WindowPerformance::AddFirstInputTiming(PerformanceEventTiming* entry) {
  DCHECK(!first_input_timing_);
  NotifyObserversOfEntry(*entry);
  first_input_timing_ = entry;
}

void WindowPerformance::QueueLongAnimationFrameTiming(
    AnimationFrameTimingInfo* info,
    std::optional<DOMPaintTimingInfo> paint_timing_info) {
  if (auto* window = DomWindow()) {
    AddLongAnimationFrameEntry(PerformanceLongAnimationFrameTiming::Create(
        info, time_origin_, cross_origin_isolated_capability_, window,
        paint_timing_info, NavigationId().web_exposed_id));
  }
}

void WindowPerformance::AddFirstPaintTiming(
    const DOMPaintTimingInfo& paint_timing_info) {
  AddPaintTiming(PerformancePaintTiming::PaintType::kFirstPaint,
                 paint_timing_info);
}

void WindowPerformance::AddFirstContentfulPaintTiming(
    const DOMPaintTimingInfo& paint_timing_info) {
  AddPaintTiming(PerformancePaintTiming::PaintType::kFirstContentfulPaint,
                 paint_timing_info);
}

void WindowPerformance::AddLongAnimationFrameEntry(PerformanceEntry* entry) {
  if (!IsLongAnimationFrameBufferFull()) {
    InsertEntryIntoSortedBuffer(long_animation_frame_buffer_, *entry);
  }

  NotifyObserversOfEntry(*entry);
}

void WindowPerformance::AddElementTiming(PerformanceElementTiming* entry) {
  if (!DomWindow()) {
    return;
  }

  TRACE_EVENT2("loading", "PerformanceElementTiming", "data",
               entry->ToTracedValue(), "frame",
               GetFrameIdForTracing(DomWindow()->GetFrame()));
  NotifyObserversOfEntry(*entry);
  AddToElementTimingBuffer(*entry);
}

void WindowPerformance::AddContainerTiming(PerformanceContainerTiming* entry) {
  DCHECK(IsContainerTimingEnabled());
  CHECK(entry->IsReadyForReporting());
  if (!DomWindow()) {
    return;
  }

  TRACE_EVENT2("loading", "PerformanceContainerTiming", "data",
               entry->ToTracedValue(), "frame",
               GetFrameIdForTracing(DomWindow()->GetFrame()));
  NotifyObserversOfEntry(*entry);
  AddToContainerTimingBuffer(*entry);
}

namespace {

// Performance Scroll Timing API: map a compositor scroll input type to the
// `scrollSource` string defined by the API.
AtomicString ScrollInputTypeToScrollSource(ui::ScrollInputType input_type) {
  switch (input_type) {
    case ui::ScrollInputType::kTouchscreen:
      return AtomicString("touch");
    case ui::ScrollInputType::kWheel:
      return AtomicString("wheel");
    case ui::ScrollInputType::kAutoscroll:
    case ui::ScrollInputType::kScrollbar:
      return AtomicString("other");
  }
}

}  // namespace

void WindowPerformance::AddScrollTiming(base::TimeTicks start_time,
                                        base::TimeTicks first_frame_time,
                                        base::TimeTicks end_time,
                                        ui::ScrollInputType input_type,
                                        Node* target) {
  CHECK(RuntimeEnabledFeatures::ScrollPerformanceTimingEnabled(
      GetExecutionContext()));
  if (!DomWindow()) {
    return;
  }

  CHECK(!start_time.is_null());
  CHECK(!first_frame_time.is_null());
  CHECK(!end_time.is_null());
  CHECK_LT(start_time, first_frame_time);
  CHECK_LE(first_frame_time, end_time);

  const AtomicString scroll_source = ScrollInputTypeToScrollSource(input_type);

  const DOMHighResTimeStamp start_dom_time =
      MonotonicTimeToDOMHighResTimeStamp(start_time);
  const DOMHighResTimeStamp first_frame_dom_time =
      MonotonicTimeToDOMHighResTimeStamp(first_frame_time);
  // Subtract clamped timestamps so duration inherits the Performance Timeline
  // time resolution.
  const DOMHighResTimeStamp duration =
      MonotonicTimeToDOMHighResTimeStamp(end_time) - start_dom_time;

  // Apply the documented exposure filter at write time. PerformanceScrollTiming
  // also defends in its `target()` getter, but filtering here keeps the stored
  // entry consistent with the intended design.
  Node* exposable_target =
      Performance::CanExposeNode(target, DomWindow()) ? target : nullptr;

  PerformanceScrollTiming* entry =
      MakeGarbageCollected<PerformanceScrollTiming>(
          start_dom_time, duration, first_frame_dom_time,
          /*delta_x=*/0, /*delta_y=*/0, scroll_source,
          /*frames_expected=*/0u, /*frames_produced=*/0u,
          /*checkerboard_time=*/0.0, exposable_target, DomWindow(),
          NavigationId().web_exposed_id);

  NotifyObserversOfEntry(*entry);
  AddToScrollTimingBuffer(*entry);
}

void WindowPerformance::AddLayoutShiftEntry(LayoutShift* entry) {
  NotifyObserversOfEntry(*entry);
  AddToLayoutShiftBuffer(*entry);
}

void WindowPerformance::AddVisibilityStateEntry(bool is_visible,
                                                base::TimeTicks timestamp) {
  VisibilityStateEntry* entry = MakeGarbageCollected<VisibilityStateEntry>(
      PageHiddenStateString(!is_visible),
      MonotonicTimeToDOMHighResTimeStamp(timestamp), DomWindow(),
      NavigationId().web_exposed_id);

  NotifyObserversOfEntry(*entry);

  if (visibility_state_buffer_.size() < kDefaultVisibilityStateEntrySize) {
    visibility_state_buffer_.push_back(entry);
  }
}

PerformanceSoftNavigation* WindowPerformance::AddSoftNavigation(
    base::TimeTicks timestamp,
    const DOMPaintTimingInfo& paint_timing_info,
    SoftNavigationContext* context) {
  PerformanceSoftNavigation* entry =
      MakeGarbageCollected<PerformanceSoftNavigation>(
          MonotonicTimeToDOMHighResTimeStamp(timestamp), paint_timing_info,
          context);

  NotifyObserversOfEntry(*entry);

  AddSoftNavigationToPerformanceTimeline(entry);
  return entry;
}

void WindowPerformance::PageVisibilityChanged() {
  PageVisibilityChangedWithTimestamp(base::TimeTicks::Now());
}

void WindowPerformance::PageVisibilityChangedWithTimestamp(
    base::TimeTicks visibility_change_timestamp) {
  // Only flush event timing data when page visibility changes from visible to
  // invisible.
  if (!GetPage()->IsPageVisible()) {
    event_timing_->OnPageHidden(visibility_change_timestamp);
    // Also flush any buffered performance entries immediately when the page
    // becomes hidden, to ensure they are not lost if the page is discarded.
    FlushPerformanceEntries();
  }
  AddVisibilityStateEntry(GetPage()->IsPageVisible(),
                          visibility_change_timestamp);
}

EventCounts* WindowPerformance::eventCounts() {
  return event_timing_->eventCounts();
}

namespace {

V8SpeculationNavigationType::Enum ToV8SpeculationNavigationType(
    mojom::blink::SpeculationAction action) {
  switch (action) {
    case mojom::blink::SpeculationAction::kPrefetch:
      return V8SpeculationNavigationType::Enum::kPrefetch;
    case mojom::blink::SpeculationAction::kPrerender:
      return V8SpeculationNavigationType::Enum::kPrerender;
    case mojom::blink::SpeculationAction::kPrerenderUntilScript:
      return V8SpeculationNavigationType::Enum::kPrerenderUntilScript;
  }
}

V8SpeculationEagernessValue::Enum ToV8SpeculationEagernessValue(
    mojom::blink::SpeculationEagerness eagerness) {
  switch (eagerness) {
    case mojom::blink::SpeculationEagerness::kConservative:
      return V8SpeculationEagernessValue::Enum::kConservative;
    case mojom::blink::SpeculationEagerness::kModerate:
      return V8SpeculationEagernessValue::Enum::kModerate;
    case mojom::blink::SpeculationEagerness::kImmediate:
      return V8SpeculationEagernessValue::Enum::kImmediate;
    case mojom::blink::SpeculationEagerness::kEager:
      return V8SpeculationEagernessValue::Enum::kEager;
  }
}

// The returned dictionaries are converted to plain JS objects, so the result
// can be serialized (e.g. with JSON.stringify() or structuredClone()). All of
// their members are required, so they're always present, even when empty or
// null.
SpeculationData* CreateSpeculationData(
    HeapVector<Member<PreloadData>> preloads,
    HeapVector<Member<PreconnectData>> preconnects,
    HeapVector<Member<SpeculationNavigationData>> navigations,
    const KURL& navigation_destination_url) {
  auto* data = SpeculationData::Create();
  data->setPreloads(std::move(preloads));
  data->setPreconnects(std::move(preconnects));
  data->setNavigations(std::move(navigations));
  // A null KURL has a null string, which is exposed as `null`.
  data->setNavigationDestinationURL(navigation_destination_url.GetString());
  return data;
}

}  // namespace

SpeculationData* WindowPerformance::getSpeculations() {
  LocalDOMWindow* window = DomWindow();
  if (!window || !window->document()) {
    return CreateSpeculationData({}, {}, {}, KURL());
  }

  Document* document = window->document();

  // Collect preloads.
  HeapVector<Member<PreloadData>> preloads;
  HeapVector<Member<PreconnectData>> preconnects;
  if (document->Fetcher()) {
    const auto& preload_records = document->Fetcher()->GetPreloadRecords();
    for (const auto& [url, info] : preload_records) {
      auto* preload = PreloadData::Create();
      preload->setUrl(url.GetString());
      preload->setAs(info.as);
      preload->setCrossorigin(ToV8CrossOriginMode(info.crossorigin));
      preload->setEarlyhint(info.early_hints);
      std::optional<DOMHighResTimeStamp> used;
      if (info.used_time.has_value()) {
        used = MonotonicTimeToDOMHighResTimeStamp(info.used_time.value());
      }
      preload->setUsed(used);
      preloads.push_back(preload);
    }

    // Collect preconnects.
    const auto& preconnect_records =
        document->Fetcher()->GetPreconnectRecords();
    for (const auto& [key, info] : preconnect_records) {
      auto* preconnect = PreconnectData::Create();
      preconnect->setOrigin(info.origin);
      preconnect->setCrossorigin(ToV8CrossOriginMode(info.crossorigin));
      preconnect->setEarlyhint(info.early_hints);
      preconnects.push_back(preconnect);
    }
  }

  // Collect navigational speculations (prefetches and prerenders).
  HeapVector<Member<SpeculationNavigationData>> navigations;
  if (DocumentSpeculationRules* spec_rules =
          DocumentSpeculationRules::FromIfExists(*document)) {
    // The renderer knows exactly which candidates were activated (immediate
    // ones plus those enacted by the pointerdown/hover/viewport heuristics),
    // so report that enacted set instead of every proposed candidate.
    const auto& candidates = spec_rules->activated_candidates();
    for (const SpeculationCandidate* candidate : candidates) {
      std::optional<Vector<String>> tags;
      // When no tag is specified, the candidate has tags=[""]
      // (a single null atom as default). Treat this as no tags.
      const auto& candidate_tags = candidate->tags();
      if (!(candidate_tags.size() == 1 && candidate_tags[0].empty())) {
        tags = candidate_tags;
      }
      auto* navigation = SpeculationNavigationData::Create();
      navigation->setType(ToV8SpeculationNavigationType(candidate->action()));
      navigation->setUrl(candidate->url().GetString());
      navigation->setTags(std::move(tags));
      navigation->setEagerness(
          ToV8SpeculationEagernessValue(candidate->eagerness()));
      navigations.push_back(navigation);
    }
  }

  return CreateSpeculationData(std::move(preloads), std::move(preconnects),
                               std::move(navigations),
                               navigation_destination_url_);
}

uint64_t WindowPerformance::interactionCount() const {
  return event_timing_->interactionCount();
}

void WindowPerformance::OnLargestContentfulPaintUpdated(
    LargestContentfulPaint* entry) {
  NotifyObserversOfEntry(*entry);
  AddLargestContentfulPaint(entry);
  if (LocalDOMWindow* window = DomWindow()) {
    window->document()->OnLargestContentfulPaintUpdated();
  }

  Element* element = entry->element();
  if (HTMLImageElement* image_element = DynamicTo<HTMLImageElement>(element)) {
    image_element->SetIsLCPElement();
    if (image_element->HasLazyLoadingAttribute()) {
      element->GetDocument().CountUse(WebFeature::kLCPImageWasLazy);
    }
  }

  if (element) {
    if (LocalFrame* local_frame = element->GetDocument().GetFrame()) {
      if (LCPCriticalPathPredictor* lcpp = local_frame->GetLCPP()) {
        KURL maybe_url;
        if (!entry->url().empty()) {
          maybe_url = KURL(entry->url());
        }
        lcpp->OnLargestContentfulPaintUpdated(*element, maybe_url);
      }
    }
  }
}

void WindowPerformance::OnInteractionContentfulPaintUpdated(
    InteractionContentfulPaint* entry) {
  NotifyObserversOfEntry(*entry);
  AddInteractionContentfulPaint(entry);
}

bool WindowPerformance::IsContainerTimingEnabled() {
  if (!container_timing_enabled_.has_value()) {
    auto* context = GetExecutionContext();
    if (context) {
      container_timing_enabled_ =
          RuntimeEnabledFeatures::ContainerTimingEnabled(context);
    } else {
      return false;
    }
  }
  return *container_timing_enabled_;
}

void WindowPerformance::ClearForWindowReuse() {
  // While `WindowPerformance` is per-`LocalDOMWindow`, metrics data is
  // typically per-`Document`. Some data (e.g. first paint, first contentful
  // paint, first input timestamp) can be captured and cached on the initially
  // empty document, so we need to clear it if clearing that document so it
  // doesn't leak to the new document.
  // TODO(crbug.com/580495627): Evaluate encapsulating per-Document state on
  // Performance / WindowPerformance so it cannot leak across LocalDOMWindow
  // reuse.
  Performance::ClearForWindowReuse();
  timing_for_reporting_ = nullptr;
}

}  // namespace blink
