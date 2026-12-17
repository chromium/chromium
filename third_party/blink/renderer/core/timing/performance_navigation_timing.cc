// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/performance_navigation_timing.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

#include "base/notreached.h"
#include "services/network/public/mojom/timing_allow_origin.mojom-blink.h"
#include "services/network/public/mojom/url_response_head.mojom-blink.h"
#include "third_party/blink/public/mojom/confidence_level.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/performance_entry.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/performance_navigation_timing.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink-forward.h"
#include "third_party/blink/public/web/web_navigation_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_object_builder.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_performance_timing_confidence_value.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_timing.h"
#include "third_party/blink/renderer/core/frame/dom_window.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/loader/document_load_timing.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/performance_entry_names.h"
#include "third_party/blink/renderer/core/timing/not_restored_reason_details.h"
#include "third_party/blink/renderer/core/timing/not_restored_reasons.h"
#include "third_party/blink/renderer/core/timing/performance.h"
#include "third_party/blink/renderer/core/timing/performance_navigation_timing_activation_start.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/delivery_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_timing_utils.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

using network::mojom::blink::NavigationDeliveryType;

namespace {

V8PerformanceTimingConfidenceValue::Enum GetNavigationConfidenceString(
    mojom::blink::ConfidenceLevel confidence) {
  return confidence == mojom::blink::ConfidenceLevel::kHigh
             ? V8PerformanceTimingConfidenceValue::Enum::kHigh
             : V8PerformanceTimingConfidenceValue::Enum::kLow;
}

mojom::blink::NavigationTimingType ToMojomNavigationTimingType(
    V8NavigationTimingType::Enum type) {
  switch (type) {
    case V8NavigationTimingType::Enum::kNavigate:
      return mojom::blink::NavigationTimingType::kNavigate;
    case V8NavigationTimingType::Enum::kReload:
      return mojom::blink::NavigationTimingType::kReload;
    case V8NavigationTimingType::Enum::kBackForward:
      return mojom::blink::NavigationTimingType::kBackForward;
    case V8NavigationTimingType::Enum::kPrerender:
      return mojom::blink::NavigationTimingType::kPrerender;
  }
  NOTREACHED();
}

// `reasons` has already been through the cross-origin masking of
// BuildNotRestoredReasons(), so this copies what script reads and nothing
// else. Children beyond `kMaxNotRestoredReasonsDepth` are truncated to an empty
// array (`[]`) to keep nesting well below Mojo and JSON limits.
mojom::blink::NotRestoredReasonsDataPtr ToNotRestoredReasonsData(
    const NotRestoredReasons* reasons,
    uint32_t depth = 0) {
  if (!reasons) {
    return nullptr;
  }

  std::optional<Vector<mojom::blink::NotRestoredReasonDetailsDataPtr>> details;
  if (const std::optional<HeapVector<Member<NotRestoredReasonDetails>>>
          reason_details = reasons->reasons()) {
    details.emplace();
    details->reserve(reason_details->size());
    for (const Member<NotRestoredReasonDetails>& detail : *reason_details) {
      details->push_back(
          mojom::blink::NotRestoredReasonDetailsData::New(detail->reason()));
    }
  }

  std::optional<Vector<mojom::blink::NotRestoredReasonsDataPtr>> children;
  if (const std::optional<HeapVector<Member<NotRestoredReasons>>>
          child_reasons = reasons->children()) {
    children.emplace();
    if (depth < mojom::blink::kMaxNotRestoredReasonsDepth) {
      children->reserve(child_reasons->size());
      for (const Member<NotRestoredReasons>& child : *child_reasons) {
        children->push_back(ToNotRestoredReasonsData(child, depth + 1));
      }
    }
  }

  std::optional<KURL> url;
  if (!reasons->url().IsNull()) {
    url = KURL(reasons->url());
  }

  return mojom::blink::NotRestoredReasonsData::New(
      reasons->src(), reasons->id(), reasons->name(), std::move(url),
      std::move(details), std::move(children));
}

}  // namespace

PerformanceNavigationTiming::PerformanceNavigationTiming(
    LocalDOMWindow& window,
    mojom::blink::ResourceTimingInfoPtr resource_timing,
    base::TimeTicks time_origin,
    uint64_t navigation_id)
    : PerformanceResourceTiming(std::move(resource_timing),
                                AtomicString("navigation"),
                                time_origin,
                                window.CrossOriginIsolatedCapability(),
                                &window,
                                navigation_id),
      ExecutionContextClient(&window),
      navigation_delivery_type_(
          window.document()->Loader()->GetNavigationDeliveryType()),
      navigation_type_(window.document()->Loader()->GetNavigationType()),
      document_timing_values_(
          window.document()->GetTiming().GetDocumentTimingValues()),
      document_load_timing_values_(window.document()
                                       ->Loader()
                                       ->GetTiming()
                                       .GetDocumentLoadTimingValues()),
      expose_cross_origin_redirect_timing_(
          ComputeExposeCrossOriginRedirectTiming(
              window,
              *document_load_timing_values_)),
      not_restored_reasons_(
          window.GetFrame() && window.GetFrame()->IsOutermostMainFrame()
              ? window.GetFrame()->GetNotRestoredReasons().Clone()
              : nullptr) {}

// https://html.spec.whatwg.org/#create-the-navigation-timing-entry
// static
bool PerformanceNavigationTiming::ComputeExposeCrossOriginRedirectTiming(
    LocalDOMWindow& window,
    const DocumentLoadTimingValues& timing_values) {
  // For a same-origin redirect chain (or no redirects at all), redirect timing
  // is always exposed.
  if (!timing_values.has_cross_origin_redirect) {
    return true;
  }

  // When the feature is disabled, retain the legacy behavior of never exposing
  // redirect timing for cross-origin redirect chains.
  if (!RuntimeEnabledFeatures::NavigationTimingRedirectTimingViaTAOEnabled()) {
    return false;
  }

  // If the navigation has no referrer ("no-referrer"), redirect timing is not
  // exposed, even if the redirect chain opts in via `Timing-Allow-Origin`.
  DocumentLoader* loader =
      window.document() ? window.document()->Loader() : nullptr;
  if (!loader || loader->GetReferrer().empty()) {
    return false;
  }

  // https://fetch.spec.whatwg.org/#concept-navigation-tao-check
  // Every redirect response in the chain must opt in to the destination origin,
  // either via "*" or by listing it explicitly.
  const SecurityOrigin* destination_origin = window.GetSecurityOrigin();
  const String destination =
      destination_origin ? destination_origin->ToString() : String();
  for (const network::mojom::blink::TimingAllowOriginPtr& tao :
       timing_values.navigation_timing_allow_check_list) {
    if (tao && tao->is_all()) {
      continue;
    }
    if (tao && tao->is_serialized_origins() && !destination.empty() &&
        tao->get_serialized_origins().Contains(destination)) {
      continue;
    }
    return false;
  }
  return true;
}

PerformanceNavigationTiming::~PerformanceNavigationTiming() = default;

const AtomicString& PerformanceNavigationTiming::entryType() const {
  return performance_entry_names::kNavigation;
}

PerformanceEntryType PerformanceNavigationTiming::EntryTypeEnum() const {
  return PerformanceEntry::EntryType::kNavigation;
}

void PerformanceNavigationTiming::Trace(Visitor* visitor) const {
  visitor->Trace(document_timing_values_);
  visitor->Trace(document_load_timing_values_);
  ExecutionContextClient::Trace(visitor);
  PerformanceResourceTiming::Trace(visitor);
}

void PerformanceNavigationTiming::OnBodyLoadFinished(
    int64_t encoded_body_size,
    int64_t decoded_body_size) {
  UpdateBodySizes(encoded_body_size, decoded_body_size);
}

DocumentLoader* PerformanceNavigationTiming::GetDocumentLoader() const {
  return DomWindow() ? DomWindow()->document()->Loader() : nullptr;
}

V8NavigationTimingType::Enum
PerformanceNavigationTiming::GetNavigationTimingType(WebNavigationType type) {
  switch (type) {
    case kWebNavigationTypeReload:
    case kWebNavigationTypeFormResubmittedReload:
      return V8NavigationTimingType::Enum::kReload;
    case kWebNavigationTypeBackForward:
    case kWebNavigationTypeFormResubmittedBackForward:
    case kWebNavigationTypeRestore:
      return V8NavigationTimingType::Enum::kBackForward;
    case kWebNavigationTypeLinkClicked:
    case kWebNavigationTypeFormSubmitted:
    case kWebNavigationTypeOther:
      return V8NavigationTimingType::Enum::kNavigate;
  }
  NOTREACHED();
}

DOMHighResTimeStamp PerformanceNavigationTiming::unloadEventStart() const {
  if (document_load_timing_values_->has_cross_origin_redirect ||
      !document_load_timing_values_->can_request_from_previous_document) {
    return 0;
  }
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->unload_event_start,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::unloadEventEnd() const {
  if (document_load_timing_values_->has_cross_origin_redirect ||
      !document_load_timing_values_->can_request_from_previous_document) {
    return 0;
  }
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->unload_event_end,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::domInteractive() const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_timing_values_->dom_interactive,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::domContentLoadedEventStart()
    const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_timing_values_->dom_content_loaded_event_start,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::domContentLoadedEventEnd()
    const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_timing_values_->dom_content_loaded_event_end,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::domComplete() const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_timing_values_->dom_complete,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::loadEventStart() const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->load_event_start,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::loadEventEnd() const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->load_event_end,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

V8NavigationTimingType PerformanceNavigationTiming::type() const {
  return V8NavigationTimingType(GetNavigationTimingType(navigation_type_));
}

AtomicString PerformanceNavigationTiming::deliveryType() const {
  switch (navigation_delivery_type_) {
    case NavigationDeliveryType::kDefault:
      return GetDeliveryType();
    case NavigationDeliveryType::kNavigationalPrefetch:
      return delivery_type_names::kNavigationalPrefetch;
    default:
      NOTREACHED();
  }
}

uint16_t PerformanceNavigationTiming::redirectCount() const {
  if (!expose_cross_origin_redirect_timing_) {
    return 0;
  }

  return document_load_timing_values_->redirect_count;
}

DOMHighResTimeStamp PerformanceNavigationTiming::redirectStart() const {
  if (!expose_cross_origin_redirect_timing_) {
    return 0;
  }
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->redirect_start,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::redirectEnd() const {
  if (!expose_cross_origin_redirect_timing_) {
    return 0;
  }
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->redirect_end,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::fetchStart() const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->fetch_start,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

DOMHighResTimeStamp PerformanceNavigationTiming::responseEnd() const {
  const base::TimeTicks response_end =
      document_load_timing_values_->response_end;
  DOMHighResTimeStamp result = Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), response_end, AllowNegativeValues(),
      CrossOriginIsolatedCapability());
  // responseEnd shouldn't precede responseStart. It can, e.g. when a
  // navigational prefetch completed before responseStart, which is clamped to
  // fetchStart. A null response_end means the response hasn't ended yet, so
  // keep returning 0 rather than responseStart.
  if (!response_end.is_null() &&
      RuntimeEnabledFeatures::
          NavigationTimingClampResponseEndToResponseStartEnabled()) {
    result = std::max(result, responseStart());
  }
  return result;
}

// Overriding PerformanceEntry's attributes.
DOMHighResTimeStamp PerformanceNavigationTiming::duration() const {
  return loadEventEnd();
}

NotRestoredReasons* PerformanceNavigationTiming::notRestoredReasons() const {
  DocumentLoader* loader = GetDocumentLoader();
  if (!loader || !loader->GetFrame()->IsOutermostMainFrame()) {
    return nullptr;
  }

  return BuildNotRestoredReasons(loader->GetFrame()->GetNotRestoredReasons());
}

PerformanceTimingConfidence* PerformanceNavigationTiming::confidence() const {
  if (DomWindow()) {
    blink::UseCounter::Count(
        DomWindow()->document(),
        WebFeature::kPerformanceNavigationTimingConfidence);
  }

  return GetConfidence();
}

PerformanceTimingConfidence* PerformanceNavigationTiming::GetConfidence()
    const {
  std::optional<RandomizedConfidenceValue> confidence =
      document_load_timing_values_->randomized_confidence;
  if (!confidence) {
    return nullptr;
  }

  return MakeGarbageCollected<PerformanceTimingConfidence>(
      confidence->first,
      V8PerformanceTimingConfidenceValue(
          GetNavigationConfidenceString(confidence->second)));
}

DOMHighResTimeStamp PerformanceNavigationTiming::criticalCHRestart() const {
  return Performance::MonotonicTimeToDOMHighResTimeStamp(
      TimeOrigin(), document_load_timing_values_->critical_ch_restart,
      AllowNegativeValues(), CrossOriginIsolatedCapability());
}

NotRestoredReasons* PerformanceNavigationTiming::BuildNotRestoredReasons(
    const mojom::blink::BackForwardCacheNotRestoredReasonsPtr& nrr) const {
  if (!nrr) {
    return nullptr;
  }

  String url;
  HeapVector<Member<NotRestoredReasonDetails>> reasons;
  HeapVector<Member<NotRestoredReasons>> children;
  for (const auto& reason : nrr->reasons) {
    NotRestoredReasonDetails* detail =
        MakeGarbageCollected<NotRestoredReasonDetails>(reason->name);
    reasons.push_back(detail);
  }
  if (nrr->same_origin_details) {
    url = nrr->same_origin_details->url.GetString();
    for (const auto& child : nrr->same_origin_details->children) {
      NotRestoredReasons* nrr_child = BuildNotRestoredReasons(child);
      // Reasons in children vector should never be null.
      CHECK(nrr_child);
      children.push_back(nrr_child);
    }
  }

  HeapVector<Member<NotRestoredReasonDetails>>* reasons_to_report;
  if (nrr->same_origin_details) {
    // Expose same-origin reasons.
    reasons_to_report = &reasons;
  } else {
    if (reasons.size() == 0) {
      // If cross-origin iframes do not have any reasons, set the reasons to
      // nullptr.
      reasons_to_report = nullptr;
    } else {
      // If cross-origin iframes have reasons, that is "masked" for the randomly
      // selected one. Expose that reason.
      reasons_to_report = &reasons;
    }
  }

  NotRestoredReasons* not_restored_reasons =
      MakeGarbageCollected<NotRestoredReasons>(
          /*src=*/nrr->src,
          /*id=*/nrr->id,
          /*name=*/nrr->name, /*url=*/url,
          /*reasons=*/reasons_to_report,
          nrr->same_origin_details ? &children : nullptr);
  return not_restored_reasons;
}

void PerformanceNavigationTiming::BuildJSONValue(
    V8ObjectBuilder& builder) const {
  PerformanceResourceTiming::BuildJSONValue(builder);
  builder.AddNumber("unloadEventStart", unloadEventStart());
  builder.AddNumber("unloadEventEnd", unloadEventEnd());
  builder.AddNumber("domInteractive", domInteractive());
  builder.AddNumber("domContentLoadedEventStart", domContentLoadedEventStart());
  builder.AddNumber("domContentLoadedEventEnd", domContentLoadedEventEnd());
  builder.AddNumber("domComplete", domComplete());
  builder.AddNumber("loadEventStart", loadEventStart());
  builder.AddNumber("loadEventEnd", loadEventEnd());
  builder.AddString("type", type().AsStringView());
  builder.AddNumber("redirectCount", redirectCount());
  builder.AddNumber(
      "activationStart",
      PerformanceNavigationTimingActivationStart::activationStart(*this));
  builder.AddNumber("criticalCHRestart", criticalCHRestart());

  if (RuntimeEnabledFeatures::BackForwardCacheNotRestoredReasonsEnabled(
          ExecutionContext::From(builder.GetScriptState()))) {
    if (auto* not_restored_reasons = notRestoredReasons()) {
      builder.Add("notRestoredReasons", not_restored_reasons);
    } else {
      builder.AddNull("notRestoredReasons");
    }
    ExecutionContext::From(builder.GetScriptState())
        ->CountUse(WebFeature::kBackForwardCacheNotRestoredReasons);
  }

  if (auto* confidence_value = GetConfidence()) {
    builder.Add("confidence", confidence_value);
  } else {
    builder.AddNull("confidence");
  }
}

mojom::blink::PerformanceNavigationTimingDataPtr
PerformanceNavigationTiming::ToNavigationTimingData() const {
  // The fields are in the order of the keys in BuildJSONValue() and its base
  // classes, so that a key present in one and missing from the other stands
  // out.
  const ExecutionContext* context = GetExecutionContext();

  mojom::blink::NotRestoredReasonsDataPtr not_restored_reasons;
  // `not_restored_reasons` stays null both when
  // `BackForwardCacheNotRestoredReasons` is disabled and when the attribute
  // value itself is null; consumers do not distinguish the two on the wire.
  if (RuntimeEnabledFeatures::BackForwardCacheNotRestoredReasonsEnabled(
          context)) {
    not_restored_reasons = ToNotRestoredReasonsData(
        BuildNotRestoredReasons(not_restored_reasons_));
  }

  mojom::blink::PerformanceTimingConfidenceDataPtr confidence;
  if (const std::optional<RandomizedConfidenceValue>& randomized_confidence =
          document_load_timing_values_->randomized_confidence) {
    confidence = mojom::blink::PerformanceTimingConfidenceData::New(
        randomized_confidence->first, randomized_confidence->second);
  }

  return mojom::blink::PerformanceNavigationTimingData::New(
      mojom::blink::PerformanceEntryData::New(name().GetString(), startTime(),
                                              duration(), navigationId()),
      ToResourceTimingData(context), unloadEventStart(), unloadEventEnd(),
      domInteractive(), domContentLoadedEventStart(),
      domContentLoadedEventEnd(), domComplete(), loadEventStart(),
      loadEventEnd(), ToMojomNavigationTimingType(type().AsEnum()),
      redirectCount(),
      PerformanceNavigationTimingActivationStart::activationStart(*this),
      criticalCHRestart(), std::move(not_restored_reasons),
      std::move(confidence));
}

}  // namespace blink
