// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/declarative_performance_observer/declarative_performance_observer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "content/browser/declarative_performance_observer/declarative_performance_observer_store.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_handle_timing.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/isolation_info.h"
#include "services/network/public/cpp/url_util.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/service_worker_router_info.mojom-shared.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/confidence_level.mojom-shared.h"
#include "third_party/blink/public/mojom/timing/performance_entry.mojom.h"
#include "third_party/blink/public/mojom/timing/performance_navigation_timing.mojom.h"
#include "third_party/blink/public/mojom/timing/performance_resource_timing.mojom.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "url/origin.h"

namespace content {

namespace {
constexpr char kDeclarativePerformanceObserverReportType[] =
    "performance-observer";

blink::mojom::PerformanceNavigationTimingDataPtr
CreateEmptyBrowserNavigationTimingData(
    std::string name,
    blink::mojom::NavigationTimingType type) {
  auto entry = blink::mojom::PerformanceEntryData::New();
  entry->name = std::move(name);

  auto resource = blink::mojom::PerformanceResourceTimingData::New();
  resource->initiator_type = "navigation";
  resource->render_blocking_status =
      blink::mojom::RenderBlockingStatusType::kNonBlocking;
  if (base::FeatureList::IsEnabled(
          blink::features::kServiceWorkerStaticRouterTimingInfo)) {
    resource->worker_router_timing =
        blink::mojom::ServiceWorkerRouterTimingData::New();
  }

  auto data = blink::mojom::PerformanceNavigationTimingData::New();
  data->entry = std::move(entry);
  data->resource = std::move(resource);
  data->type = type;
  return data;
}

blink::mojom::PerformanceNavigationTimingDataPtr BuildNavigationEntry(
    const GURL& sanitized_url,
    NavigationHandle& navigation_handle) {
  blink::mojom::PerformanceNavigationTimingDataPtr data =
      CreateEmptyBrowserNavigationTimingData(
          sanitized_url.spec(), blink::mojom::NavigationTimingType::kNavigate);
  const base::TimeTicks navigation_start = navigation_handle.NavigationStart();
  const NavigationHandleTiming& timing =
      navigation_handle.GetNavigationHandleTiming();
  blink::mojom::PerformanceResourceTimingData& resource = *data->resource;

  auto to_relative_ms = [&](base::TimeTicks t) {
    return t.is_null() ? 0.0 : (t - navigation_start).InMillisecondsF();
  };

  resource.response_start = to_relative_ms(timing.final_response_start_time);
  resource.request_start = to_relative_ms(timing.final_request_start_time);
  resource.connect_start =
      to_relative_ms(timing.final_request_connect_start_time);
  resource.connect_end = to_relative_ms(timing.final_request_connect_end_time);
  resource.domain_lookup_start =
      to_relative_ms(timing.final_request_domain_lookup_start_time);
  resource.domain_lookup_end =
      to_relative_ms(timing.final_request_domain_lookup_end_time);
  resource.secure_connection_start =
      to_relative_ms(timing.final_request_ssl_start_time);

  if (navigation_handle.WasResponseCached()) {
    resource.delivery_type = "cache";
  } else if (navigation_handle.IsPrerenderedPageActivation()) {
    resource.delivery_type = "navigational-prefetch";
  }
  return data;
}

std::string_view ToJsonString(
    std::optional<network::mojom::ServiceWorkerRouterSourceType> source) {
  if (!source.has_value()) {
    return "";
  }
  switch (*source) {
    case network::mojom::ServiceWorkerRouterSourceType::kNetwork:
      return "network";
    case network::mojom::ServiceWorkerRouterSourceType::
        kRaceNetworkAndFetchEvent:
      return "race-network-and-fetch-handler";
    case network::mojom::ServiceWorkerRouterSourceType::kFetchEvent:
      return "fetch-event";
    case network::mojom::ServiceWorkerRouterSourceType::kCache:
      return "cache";
    case network::mojom::ServiceWorkerRouterSourceType::kRaceNetworkAndCache:
      return "race-network-and-cache";
  }
  NOTREACHED();
}

std::string_view ToJsonString(blink::mojom::RenderBlockingStatusType status) {
  switch (status) {
    case blink::mojom::RenderBlockingStatusType::kBlocking:
      return "blocking";
    case blink::mojom::RenderBlockingStatusType::kNonBlocking:
      return "non-blocking";
  }
  NOTREACHED();
}

std::string_view ToJsonString(blink::mojom::NavigationTimingType type) {
  switch (type) {
    case blink::mojom::NavigationTimingType::kNavigate:
      return "navigate";
    case blink::mojom::NavigationTimingType::kReload:
      return "reload";
    case blink::mojom::NavigationTimingType::kBackForward:
      return "back_forward";
    case blink::mojom::NavigationTimingType::kPrerender:
      return "prerender";
  }
  NOTREACHED();
}

std::string_view ToJsonString(blink::mojom::ConfidenceLevel level) {
  switch (level) {
    case blink::mojom::ConfidenceLevel::kHigh:
      return "high";
    case blink::mojom::ConfidenceLevel::kLow:
      return "low";
  }
  NOTREACHED();
}

std::string SerializeUrlForReporting(const GURL& url) {
  return url.is_valid() ? network::SerializeResponseUrlForReporting(url).spec()
                        : std::string();
}

// HTTP `Server-Timing` `dur=` can overflow to `+/-Infinity` in benign
// renderers, which would hit `DUMP_WILL_BE_NOTREACHED` in `base::Value`.
base::Value FiniteDoubleOrNull(double value) {
  return std::isfinite(value) ? base::Value(value) : base::Value();
}

base::DictValue SerializeNotRestoredReasons(
    const blink::mojom::NotRestoredReasonsData& data,
    uint32_t depth = 0) {
  CHECK_LE(depth, blink::mojom::kMaxNotRestoredReasonsDepth);
  // Structured binding fails compilation if a field is added to
  // `NotRestoredReasonsData` without being serialized here.
  const auto& [src, id, name, url, reasons, children] = data;
  base::DictValue dict;
  dict.Set("src", src.has_value() ? base::Value(*src) : base::Value());
  dict.Set("id", id.has_value() ? base::Value(*id) : base::Value());
  dict.Set("url", url.has_value() ? base::Value(SerializeUrlForReporting(*url))
                                  : base::Value());
  dict.Set("name", name.has_value() ? base::Value(*name) : base::Value());
  if (reasons.has_value()) {
    base::ListValue reasons_list;
    reasons_list.reserve(reasons->size());
    for (const blink::mojom::NotRestoredReasonDetailsDataPtr& detail :
         *reasons) {
      CHECK(detail);
      const auto& [reason] = *detail;
      base::DictValue reason_dict;
      reason_dict.Set("reason", reason);
      reasons_list.Append(std::move(reason_dict));
    }
    dict.Set("reasons", std::move(reasons_list));
  } else {
    dict.Set("reasons", base::Value());
  }
  if (children.has_value()) {
    base::ListValue children_list;
    children_list.reserve(children->size());
    for (const blink::mojom::NotRestoredReasonsDataPtr& child : *children) {
      CHECK(child);
      children_list.Append(SerializeNotRestoredReasons(*child, depth + 1));
    }
    dict.Set("children", std::move(children_list));
  } else {
    dict.Set("children", base::Value());
  }
  return dict;
}

base::DictValue BuildVisibilityStateEntry(bool is_visible,
                                          double start_time = 0.0) {
  base::DictValue entry;
  entry.Set("name", is_visible ? "visible" : "hidden");
  entry.Set("entryType", "visibility-state");
  entry.Set("startTime", start_time);
  entry.Set("duration", 0.0);
  return entry;
}

base::DictValue BuildSessionEndEntry(base::TimeTicks navigation_start) {
  base::DictValue entry;
  entry.Set("name", "session-end-event");
  entry.Set("entryType", "session-end");
  base::TimeDelta relative_time = base::TimeTicks::Now() - navigation_start;
  entry.Set("startTime", relative_time.InMillisecondsF());
  entry.Set("duration", 0.0);
  return entry;
}
}  // namespace

// static
base::DictValue DeclarativePerformanceObserver::SerializeNavigationTimingData(
    const blink::mojom::PerformanceNavigationTimingData& data) {
  // Structured bindings fail compilation if a field is added to the shared
  // navigation timing mojom structs without being serialized here.
  const auto& [entry, resource, unload_event_start, unload_event_end,
               dom_interactive, dom_content_loaded_event_start,
               dom_content_loaded_event_end, dom_complete, load_event_start,
               load_event_end, type, redirect_count, activation_start,
               critical_ch_restart, not_restored_reasons, confidence] = data;
  CHECK(entry);
  CHECK(resource);
  const auto& [name, start_time, duration, navigation_id] = *entry;
  const auto& [initiator_type, delivery_type, next_hop_protocol,
               render_blocking_status, content_type, content_encoding,
               worker_start, worker_router_timing, initiator_url,
               redirect_start, redirect_end, fetch_start, domain_lookup_start,
               domain_lookup_end, connect_start, secure_connection_start,
               connect_end, request_start, response_start,
               first_interim_response_start, final_response_headers_start,
               response_end, transfer_size, encoded_body_size,
               decoded_body_size, response_status, server_timing] = *resource;

  // Set keys in Blink's `BuildJSONValue()` order for side-by-side comparison;
  // `base::DictValue` stores keys in sorted order.
  base::DictValue dict;
  dict.Set("name", name);
  dict.Set("entryType", "navigation");
  dict.Set("startTime", start_time);
  dict.Set("duration", duration);
  dict.Set("navigationId", static_cast<double>(navigation_id));

  dict.Set("initiatorType", initiator_type);
  dict.Set("deliveryType", delivery_type);
  dict.Set("nextHopProtocol", next_hop_protocol);
  dict.Set("renderBlockingStatus", ToJsonString(render_blocking_status));
  dict.Set("contentType", content_type);
  dict.Set("contentEncoding", content_encoding);
  dict.Set("workerStart", worker_start);

  if (worker_router_timing) {
    const auto& [router_evaluation_start, cache_lookup_start,
                 matched_source_type, final_source_type] =
        *worker_router_timing;
    const std::string_view matched_source = ToJsonString(matched_source_type);
    const std::string_view final_source = ToJsonString(final_source_type);
    dict.Set("workerRouterEvaluationStart", router_evaluation_start);
    dict.Set("workerCacheLookupStart", cache_lookup_start);
    if (base::FeatureList::IsEnabled(
            blink::features::
                kServiceWorkerStaticRouterTimingRouterSourceFields)) {
      dict.Set("workerMatchedRouterSource", matched_source);
      dict.Set("workerFinalRouterSource", final_source);
    }
    dict.Set("workerMatchedSourceType", matched_source);
    dict.Set("workerFinalSourceType", final_source);
  }
  if (initiator_url.has_value()) {
    dict.Set("initiatorUrl", SerializeUrlForReporting(*initiator_url));
  }

  dict.Set("redirectStart", redirect_start);
  dict.Set("redirectEnd", redirect_end);
  dict.Set("fetchStart", fetch_start);
  dict.Set("domainLookupStart", domain_lookup_start);
  dict.Set("domainLookupEnd", domain_lookup_end);
  dict.Set("connectStart", connect_start);
  dict.Set("secureConnectionStart", secure_connection_start);
  dict.Set("connectEnd", connect_end);
  dict.Set("requestStart", request_start);
  dict.Set("responseStart", response_start);
  dict.Set("firstInterimResponseStart", first_interim_response_start);
  dict.Set("finalResponseHeadersStart", final_response_headers_start);
  dict.Set("responseEnd", response_end);
  dict.Set("transferSize", static_cast<double>(transfer_size));
  dict.Set("encodedBodySize", static_cast<double>(encoded_body_size));
  dict.Set("decodedBodySize", static_cast<double>(decoded_body_size));
  dict.Set("responseStatus", int{response_status});

  base::ListValue server_timing_list;
  server_timing_list.reserve(server_timing.size());
  for (const blink::mojom::ServerTimingInfoPtr& timing : server_timing) {
    CHECK(timing);
    const auto& [/*name=*/server_timing_name,
                 /*duration=*/server_timing_duration,
                 /*description=*/server_timing_description] = *timing;
    base::DictValue timing_dict;
    timing_dict.Set("name", server_timing_name);
    timing_dict.Set("duration", FiniteDoubleOrNull(server_timing_duration));
    timing_dict.Set("description", server_timing_description);
    server_timing_list.Append(std::move(timing_dict));
  }
  dict.Set("serverTiming", std::move(server_timing_list));

  dict.Set("unloadEventStart", unload_event_start);
  dict.Set("unloadEventEnd", unload_event_end);
  dict.Set("domInteractive", dom_interactive);
  dict.Set("domContentLoadedEventStart", dom_content_loaded_event_start);
  dict.Set("domContentLoadedEventEnd", dom_content_loaded_event_end);
  dict.Set("domComplete", dom_complete);
  dict.Set("loadEventStart", load_event_start);
  dict.Set("loadEventEnd", load_event_end);
  dict.Set("type", ToJsonString(type));
  dict.Set("redirectCount", int{redirect_count});
  dict.Set("activationStart", activation_start);
  dict.Set("criticalCHRestart", critical_ch_restart);

  dict.Set("notRestoredReasons",
           not_restored_reasons
               ? base::Value(SerializeNotRestoredReasons(*not_restored_reasons))
               : base::Value());

  if (confidence) {
    const auto& [randomized_trigger_rate, value] = *confidence;
    base::DictValue confidence_dict;
    confidence_dict.Set("randomizedTriggerRate", randomized_trigger_rate);
    confidence_dict.Set("value", ToJsonString(value));
    dict.Set("confidence", std::move(confidence_dict));
  } else {
    dict.Set("confidence", base::Value());
  }

  return dict;
}

DeclarativePerformanceObserver::DeclarativePerformanceObserver(
    RenderFrameHost* rfh,
    NavigationHandle* navigation_handle)
    : DocumentUserData<DeclarativePerformanceObserver>(rfh) {
  GetContentClient()->browser()->LogWebFeatureForCurrentPage(
      rfh, blink::mojom::WebFeature::kDeclarativePerformanceObserver);

  const network::mojom::DeclarativePerformanceObserverPolicy* policy =
      navigation_handle->GetDeclarativePerformanceObserverPolicy();
  CHECK(policy);
  reporting_endpoint_ = *policy->reporting_endpoint;
  for (network::mojom::PerformanceEntryType type : policy->entry_types) {
    enabled_types_.Put(type);
  }
  if (policy->include_user_timing) {
    include_user_timing_ =
        base::flat_set<std::string>(policy->include_user_timing->begin(),
                                    policy->include_user_timing->end());
  } else {
    include_user_timing_ = std::nullopt;
  }

  navigation_start_ = navigation_handle->NavigationStart();
  committed_url_ =
      network::SerializeResponseUrlForReporting(navigation_handle->GetURL());

  network_anonymization_key_ =
      rfh->GetIsolationInfoForSubresources().network_anonymization_key();
  reporting_source_ = rfh->GetReportingSource();

  WebContents* web_contents = WebContents::FromRenderFrameHost(rfh);
  started_in_foreground_ =
      rfh->GetLifecycleState() == RenderFrameHost::LifecycleState::kActive &&
      web_contents && web_contents->GetVisibility() == Visibility::VISIBLE;

  if (enabled_types_.Has(network::mojom::PerformanceEntryType::kNavigation)) {
    navigation_entry_ =
        BuildNavigationEntry(committed_url_, *navigation_handle);
  }

  if (enabled_types_.Has(
          network::mojom::PerformanceEntryType::kVisibilityState)) {
    AddEntryToBuffer(BuildVisibilityStateEntry(started_in_foreground_));
  }

  if (DeclarativePerformanceObserverStore* store = GetEarlyFailureStore()) {
    store->SetEarlyFailurePolicy(url::Origin::Create(committed_url_),
                                 policy->capture_early_failures);
  }

  // Taking the reports deletes them from the store, so a prerendered document
  // must not take them: if the prerender is discarded they would be lost
  // without ever being sent. Leave them in the store and take them at
  // activation instead.
  if (!navigation_handle->IsInPrerenderedMainFrame()) {
    TakeEarlyFailureReports();
  }
}

DeclarativePerformanceObserver::~DeclarativePerformanceObserver() {
  EndSessionAndFlush();
  base::UmaHistogramMemoryKB("DeclarativePerformanceObserver.PeakBufferSize",
                             peak_buffer_bytes_ / 1024);
  base::UmaHistogramBoolean(
      "DeclarativePerformanceObserver.BufferLimitExceeded",
      buffer_limit_exceeded_);
}

void DeclarativePerformanceObserver::OnDidFinishNavigation(
    NavigationHandle* navigation_handle) {
  CHECK_EQ(navigation_handle->GetRenderFrameHost(), &render_frame_host(),
           base::NotFatalUntil::M160);
  CHECK(navigation_handle->IsServedFromBackForwardCache(),
        base::NotFatalUntil::M160);

  navigation_start_ = navigation_handle->NavigationStart();
  committed_url_ =
      network::SerializeResponseUrlForReporting(navigation_handle->GetURL());
  navigation_entry_.reset();
  buffered_entries_.clear();
  current_buffer_bytes_ = 0;

  // Reset `is_session_ended_` so that a new session-end entry can be appended
  // when this restored document eventually enters BFCache or is closed.
  is_session_ended_ = false;

  if (enabled_types_.Has(network::mojom::PerformanceEntryType::kNavigation)) {
    navigation_entry_ = CreateEmptyBrowserNavigationTimingData(
        committed_url_.spec(),
        blink::mojom::NavigationTimingType::kBackForward);
  }

  if (enabled_types_.Has(
          network::mojom::PerformanceEntryType::kVisibilityState)) {
    AddEntryToBuffer(BuildVisibilityStateEntry(/*is_visible=*/true));
  }
}

void DeclarativePerformanceObserver::OnPrerenderActivation(
    NavigationHandle* navigation_handle) {
  CHECK_EQ(navigation_handle->GetRenderFrameHost(), &render_frame_host(),
           base::NotFatalUntil::M160);
  CHECK(navigation_handle->IsPrerenderedPageActivation(),
        base::NotFatalUntil::M160);

  // The constructor deferred this while the page was only prerendered.
  TakeEarlyFailureReports();

  if (navigation_entry_) {
    navigation_entry_->activation_start =
        (navigation_handle->NavigationStart() - navigation_start_)
            .InMillisecondsF();
    navigation_entry_->resource->delivery_type = "navigational-prefetch";
  }

  // During prerender activation, the tab itself does not change visibility, so
  // WebContentsObserver::OnVisibilityChanged does not fire. We must explicitly
  // log a visibility entry here to reflect that the page is now visible.
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(&render_frame_host());
  if (web_contents && web_contents->GetVisibility() == Visibility::VISIBLE) {
    OnVisibilityChanged(Visibility::VISIBLE);
  }
}

void DeclarativePerformanceObserver::OnVisibilityChanged(
    Visibility visibility) {
  CHECK(render_frame_host().IsActive());
  // Once the first transition to HIDDEN has finalized the session, ignore
  // subsequent visibility transitions so the session is not reopened.
  if (is_session_ended_) {
    return;
  }
  if (enabled_types_.Has(
          network::mojom::PerformanceEntryType::kVisibilityState)) {
    base::TimeDelta relative_time = base::TimeTicks::Now() - navigation_start_;
    AddEntryToBuffer(BuildVisibilityStateEntry(
        visibility != Visibility::HIDDEN, relative_time.InMillisecondsF()));
  }
  if (visibility == Visibility::HIDDEN) {
    // Backgrounded pages may be discarded or terminated without running unload;
    // dispatch the buffered session report immediately.
    EndSessionAndFlush();
  }
}

void DeclarativePerformanceObserver::OnFrameDeleted() {
  EndSessionAndFlush();
}

void DeclarativePerformanceObserver::OnEnterBFCache() {
  EndSessionAndFlush();
}

void DeclarativePerformanceObserver::SetStoragePartitionForTesting(  // IN-TEST
    StoragePartition* storage_partition) {
  storage_partition_for_testing_ = storage_partition;
}

StoragePartition* DeclarativePerformanceObserver::GetStoragePartition() const {
  return storage_partition_for_testing_.has_value()
             ? storage_partition_for_testing_->get()
             : render_frame_host().GetStoragePartition();
}

void DeclarativePerformanceObserver::QueueAndSendReport(const GURL& url,
                                                        base::DictValue body) {
  StoragePartition* storage_partition = GetStoragePartition();
  if (!storage_partition) {
    return;
  }
  network::mojom::NetworkContext* network_context =
      storage_partition->GetNetworkContext();
  network_context->QueueReport(kDeclarativePerformanceObserverReportType,
                               reporting_endpoint_, url, reporting_source_,
                               network_anonymization_key_, std::move(body));
  // Immediately dispatch the queued report without expiring `reporting_source_`
  // so that multiple reports across the document's lifecycle (early failure
  // reports, BackForwardCache entry, or session end) are delivered as soon as
  // they are queued rather than waiting for the periodic Reporting API timer.
  network_context->SendReportsForSource(reporting_source_);
}

void DeclarativePerformanceObserver::FlushMetrics() {
  if (!navigation_entry_ && buffered_entries_.empty()) {
    return;
  }

  base::ListValue entries;
  if (navigation_entry_) {
    entries.reserve(buffered_entries_.size() + 1);
    entries.Append(SerializeNavigationTimingData(*navigation_entry_));
    navigation_entry_.reset();
    for (base::Value& entry : buffered_entries_) {
      entries.Append(std::move(entry));
    }
  } else {
    entries = std::move(buffered_entries_);
  }
  buffered_entries_.clear();
  current_buffer_bytes_ = 0;

  base::DictValue body;
  body.Set("entries", std::move(entries));

  QueueAndSendReport(committed_url_, std::move(body));
}

void DeclarativePerformanceObserver::AppendSessionEndEntry() {
  if (is_session_ended_) {
    return;
  }
  is_session_ended_ = true;

  if (enabled_types_.Has(
          network::mojom::PerformanceEntryType::kVisibilityState) ||
      enabled_types_.Has(network::mojom::PerformanceEntryType::kNavigation)) {
    AddEntryToBuffer(BuildSessionEndEntry(navigation_start_));
  }
}

void DeclarativePerformanceObserver::EndSessionAndFlush() {
  if (is_session_ended_) {
    return;
  }
  // A prerendered page discarded without activation was never presented to the
  // user, so reporting its timeline would attribute a page view that never
  // happened. The lifecycle state is still kPrerendering on every discard path:
  // neither ClosePage(kPrerenderDiscard) nor FrameTree::Shutdown() transitions
  // it before the frame is deleted.
  if (render_frame_host().GetLifecycleState() ==
      RenderFrameHost::LifecycleState::kPrerendering) {
    return;
  }
  AppendSessionEndEntry();
  FlushMetrics();
}

void DeclarativePerformanceObserver::AddEntryToBuffer(base::DictValue entry) {
  size_t max_entries = max_buffered_entries_for_testing_
                           ? max_buffered_entries_for_testing_
                           : kMaxBufferedEntries;
  if (buffered_entries_.size() >= max_entries) {
    return;
  }
  size_t entry_size = entry.EstimateMemoryUsage();
  if (current_buffer_bytes_ + entry_size > kMaxDocumentBufferBytes) {
    buffer_limit_exceeded_ = true;
    return;
  }
  current_buffer_bytes_ += entry_size;
  peak_buffer_bytes_ = std::max(peak_buffer_bytes_, current_buffer_bytes_);
  buffered_entries_.Append(std::move(entry));
}

// static
void DeclarativePerformanceObserver::Bind(
    RenderFrameHost* rfh,
    mojo::PendingReceiver<blink::mojom::DeclarativePerformanceObserverHost>
        receiver) {
  auto* observer = DeclarativePerformanceObserver::GetForCurrentDocument(rfh);
  if (observer) {
    observer->BindReceiver(std::move(receiver));
  }
}

void DeclarativePerformanceObserver::BindReceiver(
    mojo::PendingReceiver<blink::mojom::DeclarativePerformanceObserverHost>
        receiver) {
  if (receiver_.is_bound()) {
    mojo::ReportBadMessage(
        "DeclarativePerformanceObserver rebinding is prohibited.");
    return;
  }
  receiver_.Bind(std::move(receiver));
}

void DeclarativePerformanceObserver::DidObservePerformanceEntries(
    std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries) {
  // Once the session has been finalized (e.g. on the first transition to
  // HIDDEN), drop entries arriving while the document remains open so they do
  // not accumulate in memory until teardown.
  if (is_session_ended_) {
    return;
  }
  for (auto& entry : entries) {
    switch (entry->which()) {
      case blink::mojom::DeclarativePerformanceEntry::Tag::kMark: {
        auto& mark = *entry->get_mark();
        if (!enabled_types_.Has(network::mojom::PerformanceEntryType::kMark)) {
          continue;
        }
        // `performance.mark(name, {startTime})` accepts any non-negative
        // finite `DOMHighResTimeStamp`, so values above `int64_t` max
        // microseconds saturate `base::Milliseconds()` to `TimeDelta::Max()`.
        // Skip saturated entries rather than calling `mojo::ReportBadMessage`
        // because valid web content can produce them, and `InMillisecondsF()`
        // would return `+/-inf` and hit `DUMP_WILL_BE_NOTREACHED` in
        // `base::Value`.
        if (mark.start_time.is_inf()) {
          continue;
        }
        if (include_user_timing_ &&
            !include_user_timing_->contains(mark.name)) {
          continue;
        }

        base::DictValue dict;
        dict.Set("name", mark.name);
        dict.Set("entryType", "mark");
        dict.Set("startTime", mark.start_time.InMillisecondsF());
        dict.Set("duration", 0.0);

        if (mark.detail.has_value()) {
          dict.Set("detail", std::move(mark.detail).value());
        }
        AddEntryToBuffer(std::move(dict));
        break;
      }
      case blink::mojom::DeclarativePerformanceEntry::Tag::kLcp: {
        auto& lcp = entry->get_lcp();
        if (!enabled_types_.Has(network::mojom::PerformanceEntryType::
                                    kLargestContentfulPaint)) {
          continue;
        }
        if (lcp->start_time.is_inf() || lcp->render_time.is_inf() ||
            lcp->load_time.is_inf()) {
          continue;
        }

        base::DictValue dict;
        dict.Set("name", "");
        dict.Set("entryType", "largest-contentful-paint");
        dict.Set("startTime", lcp->start_time.InMillisecondsF());
        dict.Set("duration", 0.0);
        dict.Set("size", static_cast<double>(lcp->size));
        dict.Set("renderTime", lcp->render_time.InMillisecondsF());
        dict.Set("loadTime", lcp->load_time.InMillisecondsF());
        dict.Set("id", lcp->id.value_or(""));
        std::string lcp_url = "";
        if (lcp->url.has_value() && !lcp->url->empty()) {
          GURL url(lcp->url.value());
          if (url.is_valid()) {
            lcp_url = network::SerializeResponseUrlForReporting(url).spec();
          } else {
            lcp_url = lcp->url.value();
          }
        }
        dict.Set("url", lcp_url);
        dict.Set("element", lcp->element.value_or(""));

        AddEntryToBuffer(std::move(dict));
        break;
      }
    }
  }
}

// static
void DeclarativePerformanceObserver::RecordEarlyNavigationFailure(
    NavigationHandle* handle,
    StoragePartition* partition) {
  if (!base::FeatureList::IsEnabled(
          blink::features::kDeclarativePerformanceObserver) ||
      !blink::features::
           kDeclarativePerformanceObserverSupportCaptureEarlyFailures.Get()) {
    return;
  }

  if (!handle || !partition) {
    return;
  }

  url::Origin origin = url::Origin::Create(handle->GetURL());
  auto* partition_impl = static_cast<StoragePartitionImpl*>(partition);

  // Early failures are captured before a document commits or any observer can
  // register on the page. We consult the persistent partition-scoped policy
  // cache to check if the target origin previously opted into capture.
  auto* store = partition_impl->GetDeclarativePerformanceObserverStore();
  if (!store || !store->HasEarlyFailurePolicy(origin)) {
    return;
  }

  base::TimeTicks now = base::TimeTicks::Now();
  base::TimeTicks nav_start = handle->NavigationStart();
  if (nav_start.is_null() || nav_start > now) {
    nav_start = now;
  }

  blink::mojom::PerformanceNavigationTimingDataPtr entry =
      CreateEmptyBrowserNavigationTimingData(
          origin.GetURL().spec(),
          blink::mojom::NavigationTimingType::kNavigate);
  // TODO(crbug.com/587822046): Failure time is carried in `duration` until the
  // explainer settles where pre-header failure timestamps belong
  // (https://github.com/explainers-by-googlers/declarative-performance-observer/issues/6).
  entry->entry->duration = (now - nav_start).InMillisecondsF();

  // `NavigationRequest` only populates `NavigationHandleTiming`'s DNS, connect,
  // and SSL fields when a response head arrives
  // (`UpdateNavigationHandleTimingsOnResponseReceived()`), whereas this path
  // runs before any response head is received (when `!response()`). Leave
  // network stage timestamps at their 0 default rather than reading
  // `NavigationHandleTiming` (which would either be null or, if a post-redirect
  // failure ever reaches here, carry the prior redirect hop's timings instead
  // of the failed request's).
  store->StoreEarlyFailureReport(origin, SerializeNavigationTimingData(*entry));
}

// static
void DeclarativePerformanceObserver::FlushAbortedPostHeaderNavigation(
    NavigationHandle* handle,
    const url::Origin& origin,
    StoragePartition* partition,
    const std::optional<base::flat_map<std::string, std::string>>&
        reporting_endpoints) {
  if (!handle || !partition || !GURL::SchemeIsCryptographic(origin.scheme())) {
    return;
  }

  const network::mojom::DeclarativePerformanceObserverPolicy* policy =
      handle->GetDeclarativePerformanceObserverPolicy();
  if (!policy || !policy->reporting_endpoint) {
    return;
  }

  const GURL sanitized_url =
      network::SerializeResponseUrlForReporting(handle->GetURL());
  if (!sanitized_url.is_valid()) {
    return;
  }

  base::ListValue entries;
  if (std::ranges::contains(
          policy->entry_types,
          network::mojom::PerformanceEntryType::kNavigation)) {
    blink::mojom::PerformanceNavigationTimingDataPtr nav_entry =
        BuildNavigationEntry(sanitized_url, *handle);
    entries.Append(SerializeNavigationTimingData(*nav_entry));
  }
  if (std::ranges::contains(
          policy->entry_types,
          network::mojom::PerformanceEntryType::kVisibilityState)) {
    WebContents* web_contents = handle->GetWebContents();
    entries.Append(BuildVisibilityStateEntry(
        web_contents && web_contents->GetVisibility() == Visibility::VISIBLE));
  }
  if (entries.empty()) {
    return;
  }
  entries.Append(BuildSessionEndEntry(handle->NavigationStart()));

  // `SetDocumentReportingEndpoints` requires
  // `IsolationInfo::RequestType::kOther` rather than
  // `NavigationHandle::GetIsolationInfo()` (`kMainFrame`).
  const net::IsolationInfo isolation_info =
      net::IsolationInfo::CreateForInternalRequest(origin);
  const base::UnguessableToken reporting_source =
      base::UnguessableToken::Create();
  network::mojom::NetworkContext* network_context =
      partition->GetNetworkContext();
  if (reporting_endpoints && !reporting_endpoints->empty()) {
    network_context->SetDocumentReportingEndpoints(
        reporting_source, origin, isolation_info, *reporting_endpoints);
  }
  network_context->QueueReport(
      kDeclarativePerformanceObserverReportType, *policy->reporting_endpoint,
      sanitized_url, reporting_source,
      isolation_info.network_anonymization_key(),
      base::DictValue().Set("entries", std::move(entries)));
  network_context->SendReportsAndRemoveSource(reporting_source);
}

DeclarativePerformanceObserverStore*
DeclarativePerformanceObserver::GetEarlyFailureStore() const {
  // The storage partition associated with the RenderFrameHost is guaranteed to
  // be a `StoragePartitionImpl` in production and in all standard test
  // harnesses. `storage_partition_for_testing_` is deliberately not consulted
  // here: it can hold a `TestStoragePartition`, which is not a
  // `StoragePartitionImpl`.
  auto* partition = static_cast<StoragePartitionImpl*>(
      render_frame_host().GetStoragePartition());
  return partition ? partition->GetDeclarativePerformanceObserverStore()
                   : nullptr;
}

void DeclarativePerformanceObserver::TakeEarlyFailureReports() {
  DeclarativePerformanceObserverStore* store = GetEarlyFailureStore();
  if (!store) {
    return;
  }
  store->TakeEarlyFailureReports(
      url::Origin::Create(committed_url_),
      base::BindOnce(
          &DeclarativePerformanceObserver::OnEarlyFailureReportsTaken,
          weak_factory_.GetWeakPtr()));
}

void DeclarativePerformanceObserver::OnEarlyFailureReportsTaken(
    base::ListValue reports) {
  for (auto& val : reports) {
    if (val.is_dict()) {
      base::DictValue entry = std::move(val).TakeDict();

      std::string* name_url = entry.FindString("name");
      GURL failed_url = name_url ? GURL(*name_url) : committed_url_;

      base::DictValue report_body;
      base::ListValue entries_list;
      entries_list.Append(base::Value(std::move(entry)));
      report_body.Set("entries", std::move(entries_list));

      // Dispatch each early failure report individually rather than batching
      // across the loop so that each failed navigation is delivered in its own
      // HTTP POST request instead of combining multiple navigations into a
      // single payload.
      QueueAndSendReport(failed_url, std::move(report_body));
    }
  }
}

DOCUMENT_USER_DATA_KEY_IMPL(DeclarativePerformanceObserver);

}  // namespace content
