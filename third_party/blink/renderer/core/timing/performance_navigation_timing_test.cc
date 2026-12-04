// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/performance_navigation_timing.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "services/network/public/mojom/load_timing_info.mojom-blink.h"
#include "services/network/public/mojom/service_worker_router_info.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/back_forward_cache_not_restored_reasons.mojom-blink.h"
#include "third_party/blink/public/mojom/confidence_level.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/performance_entry.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/performance_navigation_timing.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/performance_resource_timing.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink.h"
#include "third_party/blink/public/web/web_navigation_type.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_timing.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/loader/document_load_timing.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/json/json_parser.h"
#include "third_party/blink/renderer/platform/json/json_values.h"
#include "third_party/blink/renderer/platform/loader/fetch/service_worker_router_info.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "v8/include/v8-json.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-primitive.h"

namespace blink {

namespace {

base::TimeTicks TimeOrigin() {
  return base::TimeTicks() + base::Seconds(1);
}

base::TimeTicks At(int milliseconds) {
  return TimeOrigin() + base::Milliseconds(milliseconds);
}

// The strings script reads for the enum fields of the mojom structs.
String ToScriptString(mojom::blink::RenderBlockingStatusType status) {
  switch (status) {
    case mojom::blink::RenderBlockingStatusType::kBlocking:
      return "blocking";
    case mojom::blink::RenderBlockingStatusType::kNonBlocking:
      return "non-blocking";
  }
  NOTREACHED();
}

String ToScriptString(mojom::blink::NavigationTimingType type) {
  switch (type) {
    case mojom::blink::NavigationTimingType::kNavigate:
      return "navigate";
    case mojom::blink::NavigationTimingType::kReload:
      return "reload";
    case mojom::blink::NavigationTimingType::kBackForward:
      return "back_forward";
    case mojom::blink::NavigationTimingType::kPrerender:
      return "prerender";
  }
  NOTREACHED();
}

String ToScriptString(mojom::blink::ConfidenceLevel level) {
  switch (level) {
    case mojom::blink::ConfidenceLevel::kHigh:
      return "high";
    case mojom::blink::ConfidenceLevel::kLow:
      return "low";
  }
  NOTREACHED();
}

String ToScriptString(
    std::optional<network::mojom::ServiceWorkerRouterSourceType> source) {
  if (!source.has_value()) {
    return "";
  }
  return ServiceWorkerRouterInfo::GetRouterSourceTypeString(*source);
}

// Reads the keys of a parsed JSON object and tracks each read key, so that a
// test fails on duplicate reads or when the object has a key that it never
// read. An accessor fails the test when its key is absent or holds another
// type.
class JsonKeyReader {
 public:
  explicit JsonKeyReader(const JSONObject& object) : object_(object) {}

  double Number(const String& key) {
    double value = 0;
    EXPECT_TRUE(object_->GetDouble(key, &value)) << key;
    RecordKeyRead(key);
    return value;
  }

  String Text(const String& key) {
    String value;
    EXPECT_TRUE(object_->GetString(key, &value)) << key;
    RecordKeyRead(key);
    return value;
  }

  const JSONArray* Array(const String& key) {
    const JSONArray* value = object_->GetArray(key);
    EXPECT_TRUE(value) << key;
    RecordKeyRead(key);
    return value;
  }

  // Returns null when the value is JSON null.
  const JSONObject* ObjectOrNull(const String& key) {
    const JSONValue* value = object_->Get(key);
    EXPECT_TRUE(value) << key;
    RecordKeyRead(key);
    return JSONObject::Cast(value);
  }

  bool HasReadEveryKey() const { return keys_read_.size() == object_->size(); }

 private:
  void RecordKeyRead(const String& key) {
    EXPECT_TRUE(keys_read_.insert(key).is_new_entry) << key;
  }

  const raw_ref<const JSONObject> object_;
  HashSet<String> keys_read_;
};

// Returns a null String when the value is JSON null.
String TextOrNull(const JSONObject& object, const String& key) {
  String text;
  const JSONValue* value = object.Get(key);
  EXPECT_TRUE(value) << key;
  if (value && !value->IsNull()) {
    EXPECT_TRUE(value->AsString(&text)) << key;
  }
  return text;
}

void ExpectNotRestoredReasonsEqual(
    const JSONObject& json,
    const mojom::blink::NotRestoredReasonsData& data) {
  EXPECT_EQ(json.size(), 6u);
  EXPECT_EQ(TextOrNull(json, "src"), data.src);
  EXPECT_EQ(TextOrNull(json, "id"), data.id);
  EXPECT_EQ(TextOrNull(json, "name"), data.name);
  EXPECT_EQ(TextOrNull(json, "url"),
            data.url.has_value()
                ? (data.url->IsEmpty() ? g_empty_string : data.url->GetString())
                : String());

  const JSONArray* reasons = json.GetArray("reasons");
  if (reasons) {
    ASSERT_NE(data.reasons, std::nullopt);
    ASSERT_EQ(reasons->size(), data.reasons->size());
    for (wtf_size_t i = 0; i < reasons->size(); ++i) {
      const JSONObject* reason = JSONObject::Cast(reasons->at(i));
      ASSERT_TRUE(reason);
      EXPECT_EQ(reason->size(), 1u);
      EXPECT_EQ(TextOrNull(*reason, "reason"), (*data.reasons)[i]->reason);
    }
  } else {
    EXPECT_EQ(data.reasons, std::nullopt);
  }

  const JSONArray* children = json.GetArray("children");
  if (children) {
    ASSERT_NE(data.children, std::nullopt);
    ASSERT_EQ(children->size(), data.children->size());
    for (wtf_size_t i = 0; i < children->size(); ++i) {
      const JSONObject* child = JSONObject::Cast(children->at(i));
      ASSERT_TRUE(child);
      ExpectNotRestoredReasonsEqual(*child, *(*data.children)[i]);
    }
  } else {
    EXPECT_EQ(data.children, std::nullopt);
  }
}

}  // namespace

class PerformanceNavigationTimingTest : public PageTestBase {
 protected:
  V8NavigationTimingType::Enum GetNavigationTimingType(WebNavigationType type) {
    return PerformanceNavigationTiming::GetNavigationTimingType(type);
  }

  PerformanceNavigationTiming* MakeEntry(
      mojom::blink::ResourceTimingInfoPtr info) {
    return MakeGarbageCollected<PerformanceNavigationTiming>(
        *GetFrame().DomWindow(), std::move(info), TimeOrigin(),
        /*navigation_id=*/7u);
  }

  // Builds an entry whose timestamps, strings and sizes differ from each
  // other wherever the attributes allow it, so that a field filled from the
  // wrong attribute is a mismatch rather than 0 == 0.
  PerformanceNavigationTiming* MakeEntryWithDistinctValues() {
    auto connect_timing =
        network::mojom::blink::LoadTimingInfoConnectTiming::New();
    connect_timing->domain_lookup_start = At(3);
    connect_timing->domain_lookup_end = At(4);
    connect_timing->connect_start = At(5);
    connect_timing->connect_end = At(6);
    connect_timing->ssl_start = At(7);

    auto load_timing = network::mojom::blink::LoadTimingInfo::New();
    load_timing->request_start = At(2);
    load_timing->connect_timing = std::move(connect_timing);
    load_timing->send_start = At(8);
    load_timing->receive_headers_start = At(9);
    load_timing->receive_non_informational_headers_start = At(10);
    load_timing->service_worker_start_time = At(11);
    load_timing->service_worker_router_evaluation_start = At(12);
    load_timing->service_worker_cache_lookup_start = At(13);

    auto router_info = network::mojom::blink::ServiceWorkerRouterInfo::New();
    router_info->matched_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kNetwork;
    router_info->actual_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kFetchEvent;

    auto info = mojom::blink::ResourceTimingInfo::New();
    info->name = "https://example.com/navigation";
    info->start_time = At(1);
    info->alpn_negotiated_protocol = "h3";
    info->connection_info = "h3";
    info->timing = std::move(load_timing);
    info->last_redirect_end_time = At(14);
    info->response_end = At(15);
    info->cache_state = mojom::blink::CacheState::kNone;
    info->encoded_body_size = 111u;
    info->decoded_body_size = 222u;
    info->is_secure_transport = true;
    info->allow_timing_details = true;
    info->render_blocking_status = true;
    info->response_status = 201;
    info->content_type = "text/html";
    info->content_encoding = "gzip";
    info->initiator_url = KURL("https://example.com/referrer");
    info->service_worker_router_info = std::move(router_info);
    info->server_timing.push_back(
        mojom::blink::ServerTimingInfo::New("db", 42.5, "database query"));
    info->server_timing.push_back(
        mojom::blink::ServerTimingInfo::New("cache", 1.25, "cache lookup"));

    DocumentTimingValues* document_timing_values =
        GetDocument().GetTiming().GetDocumentTimingValues();
    document_timing_values->dom_interactive = At(20);
    document_timing_values->dom_content_loaded_event_start = At(21);
    document_timing_values->dom_content_loaded_event_end = At(22);
    document_timing_values->dom_complete = At(23);

    DocumentLoadTimingValues* load_timing_values =
        GetDocument().Loader()->GetTiming().GetDocumentLoadTimingValues();
    load_timing_values->unload_event_start = At(24);
    load_timing_values->unload_event_end = At(25);
    load_timing_values->load_event_start = At(26);
    load_timing_values->load_event_end = At(27);
    load_timing_values->activation_start = At(28);
    load_timing_values->critical_ch_restart = At(29);
    load_timing_values->redirect_start = At(30);
    load_timing_values->redirect_end = At(31);
    load_timing_values->fetch_start = At(32);
    load_timing_values->response_end = At(33);
    load_timing_values->redirect_count = 3;
    load_timing_values->randomized_confidence =
        RandomizedConfidenceValue(0.25, mojom::blink::ConfidenceLevel::kHigh);

    // A same-origin frame with a reason and a cross-origin child whose details
    // are masked, to cover both the set and the null form of each field.
    auto cross_origin_child =
        mojom::blink::BackForwardCacheNotRestoredReasons::New();
    cross_origin_child->src = "https://other.example/frame.html";
    cross_origin_child->id = "child-id";

    auto root_details =
        mojom::blink::SameOriginBfcacheNotRestoredDetails::New();
    root_details->url = KURL("https://example.com/navigation");
    root_details->children.push_back(std::move(cross_origin_child));

    auto not_restored_reasons =
        mojom::blink::BackForwardCacheNotRestoredReasons::New();
    not_restored_reasons->reasons.push_back(
        mojom::blink::BFCacheBlockingDetailedReason::New("websocket",
                                                         /*source=*/nullptr));
    not_restored_reasons->same_origin_details = std::move(root_details);
    GetFrame().SetNotRestoredReasons(std::move(not_restored_reasons));

    return MakeEntry(std::move(info));
  }

  // Returns JSON.parse(JSON.stringify(entry.toJSON())).
  std::unique_ptr<JSONValue> ToJSONFromScript(
      PerformanceNavigationTiming* entry) {
    ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
    ScriptState::Scope scope(script_state);
    V8DoNotRunMicrotasksScope microtasks_scope(script_state);
    v8::Local<v8::String> json =
        v8::JSON::Stringify(script_state->GetContext(),
                            entry->toJSONForBinding(script_state).V8Object())
            .ToLocalChecked();
    return ParseJSON(ToCoreString(script_state->GetIsolate(), json));
  }

  // Checks that ToNavigationTimingData() has, for every key of toJSON(), a
  // field holding the value script reads, and that the struct passes Mojo
  // validation.
  void ExpectDataMatchesToJSON(PerformanceNavigationTiming* entry) {
    std::unique_ptr<JSONValue> script_value = ToJSONFromScript(entry);
    const JSONObject* json = JSONObject::Cast(script_value.get());
    ASSERT_TRUE(json);
    JsonKeyReader keys(*json);

    mojom::blink::PerformanceNavigationTimingDataPtr data =
        entry->ToNavigationTimingData();

    // PerformanceEntry.
    EXPECT_EQ(keys.Text("name"), data->entry->name);
    EXPECT_EQ(keys.Text("entryType"), "navigation");
    EXPECT_EQ(keys.Number("startTime"), data->entry->start_time);
    EXPECT_EQ(keys.Number("duration"), data->entry->duration);
    EXPECT_EQ(keys.Number("navigationId"),
              static_cast<double>(data->entry->navigation_id));

    // PerformanceResourceTiming.
    const mojom::blink::PerformanceResourceTimingData& resource =
        *data->resource;
    EXPECT_EQ(keys.Text("initiatorType"), resource.initiator_type);
    EXPECT_EQ(keys.Text("deliveryType"), resource.delivery_type);
    EXPECT_EQ(keys.Text("nextHopProtocol"), resource.next_hop_protocol);
    EXPECT_EQ(keys.Text("renderBlockingStatus"),
              ToScriptString(resource.render_blocking_status));
    EXPECT_EQ(keys.Text("contentType"), resource.content_type);
    EXPECT_EQ(keys.Text("contentEncoding"), resource.content_encoding);
    EXPECT_EQ(keys.Number("workerStart"), resource.worker_start);
    const ExecutionContext* context = entry->GetExecutionContext();
    if (const mojom::blink::ServiceWorkerRouterTimingDataPtr& router =
            resource.worker_router_timing) {
      EXPECT_EQ(keys.Number("workerRouterEvaluationStart"),
                router->router_evaluation_start);
      EXPECT_EQ(keys.Number("workerCacheLookupStart"),
                router->cache_lookup_start);
      EXPECT_EQ(keys.Text("workerMatchedSourceType"),
                ToScriptString(router->matched_source_type));
      EXPECT_EQ(keys.Text("workerFinalSourceType"),
                ToScriptString(router->final_source_type));
      if (RuntimeEnabledFeatures::
              ServiceWorkerStaticRouterTimingRouterSourceFieldsEnabled(
                  context)) {
        EXPECT_EQ(keys.Text("workerMatchedRouterSource"),
                  ToScriptString(router->matched_source_type));
        EXPECT_EQ(keys.Text("workerFinalRouterSource"),
                  ToScriptString(router->final_source_type));
      }
    }
    if (resource.initiator_url.has_value()) {
      EXPECT_EQ(keys.Text("initiatorUrl"),
                resource.initiator_url->IsEmpty()
                    ? g_empty_string
                    : resource.initiator_url->GetString());
    }
    EXPECT_EQ(keys.Number("redirectStart"), resource.redirect_start);
    EXPECT_EQ(keys.Number("redirectEnd"), resource.redirect_end);
    EXPECT_EQ(keys.Number("fetchStart"), resource.fetch_start);
    EXPECT_EQ(keys.Number("domainLookupStart"), resource.domain_lookup_start);
    EXPECT_EQ(keys.Number("domainLookupEnd"), resource.domain_lookup_end);
    EXPECT_EQ(keys.Number("connectStart"), resource.connect_start);
    EXPECT_EQ(keys.Number("secureConnectionStart"),
              resource.secure_connection_start);
    EXPECT_EQ(keys.Number("connectEnd"), resource.connect_end);
    EXPECT_EQ(keys.Number("requestStart"), resource.request_start);
    EXPECT_EQ(keys.Number("responseStart"), resource.response_start);
    EXPECT_EQ(keys.Number("firstInterimResponseStart"),
              resource.first_interim_response_start);
    EXPECT_EQ(keys.Number("finalResponseHeadersStart"),
              resource.final_response_headers_start);
    EXPECT_EQ(keys.Number("responseEnd"), resource.response_end);
    EXPECT_EQ(keys.Number("transferSize"),
              static_cast<double>(resource.transfer_size));
    EXPECT_EQ(keys.Number("encodedBodySize"),
              static_cast<double>(resource.encoded_body_size));
    EXPECT_EQ(keys.Number("decodedBodySize"),
              static_cast<double>(resource.decoded_body_size));
    EXPECT_EQ(keys.Number("responseStatus"), resource.response_status);
    const JSONArray* server_timing = keys.Array("serverTiming");
    ASSERT_TRUE(server_timing);
    ASSERT_EQ(server_timing->size(), resource.server_timing.size());
    for (wtf_size_t i = 0; i < server_timing->size(); ++i) {
      const JSONObject* timing_json = JSONObject::Cast(server_timing->at(i));
      ASSERT_TRUE(timing_json);
      JsonKeyReader timing_keys(*timing_json);
      const mojom::blink::ServerTimingInfo& timing = *resource.server_timing[i];
      EXPECT_EQ(timing_keys.Text("name"), timing.name);
      EXPECT_EQ(timing_keys.Number("duration"), timing.duration);
      EXPECT_EQ(timing_keys.Text("description"), timing.description);
      EXPECT_TRUE(timing_keys.HasReadEveryKey());
    }

    // PerformanceNavigationTiming.
    EXPECT_EQ(keys.Number("unloadEventStart"), data->unload_event_start);
    EXPECT_EQ(keys.Number("unloadEventEnd"), data->unload_event_end);
    EXPECT_EQ(keys.Number("domInteractive"), data->dom_interactive);
    EXPECT_EQ(keys.Number("domContentLoadedEventStart"),
              data->dom_content_loaded_event_start);
    EXPECT_EQ(keys.Number("domContentLoadedEventEnd"),
              data->dom_content_loaded_event_end);
    EXPECT_EQ(keys.Number("domComplete"), data->dom_complete);
    EXPECT_EQ(keys.Number("loadEventStart"), data->load_event_start);
    EXPECT_EQ(keys.Number("loadEventEnd"), data->load_event_end);
    EXPECT_EQ(keys.Text("type"), ToScriptString(data->type));
    EXPECT_EQ(keys.Number("redirectCount"), data->redirect_count);
    EXPECT_EQ(keys.Number("activationStart"), data->activation_start);
    EXPECT_EQ(keys.Number("criticalCHRestart"), data->critical_ch_restart);
    if (RuntimeEnabledFeatures::BackForwardCacheNotRestoredReasonsEnabled(
            context)) {
      const JSONObject* reasons = keys.ObjectOrNull("notRestoredReasons");
      if (reasons) {
        ASSERT_TRUE(data->not_restored_reasons);
        ExpectNotRestoredReasonsEqual(*reasons, *data->not_restored_reasons);
      } else {
        EXPECT_FALSE(data->not_restored_reasons);
      }
    } else {
      EXPECT_FALSE(data->not_restored_reasons);
    }
    const JSONObject* confidence_json = keys.ObjectOrNull("confidence");
    if (confidence_json) {
      ASSERT_TRUE(data->confidence);
      JsonKeyReader confidence_keys(*confidence_json);
      EXPECT_EQ(confidence_keys.Number("randomizedTriggerRate"),
                data->confidence->randomized_trigger_rate);
      EXPECT_EQ(confidence_keys.Text("value"),
                ToScriptString(data->confidence->value));
      EXPECT_TRUE(confidence_keys.HasReadEveryKey());
    } else {
      EXPECT_FALSE(data->confidence);
    }

    // toJSON() has no key without a field. This also catches an optional
    // field that is null while script sees its key.
    EXPECT_TRUE(keys.HasReadEveryKey());

    // No non-nullable field is null: the struct passes Mojo validation and
    // round-trips identically.
    Vector<uint8_t> bytes =
        mojom::blink::PerformanceNavigationTimingData::Serialize(&data);
    mojom::blink::PerformanceNavigationTimingDataPtr copy;
    ASSERT_TRUE(mojom::blink::PerformanceNavigationTimingData::Deserialize(
        bytes, &copy));
    EXPECT_EQ(copy, data);
  }
};

TEST_F(PerformanceNavigationTimingTest, GetNavigationTimingType) {
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);
  V8NavigationTimingType::Enum returned_type =
      GetNavigationTimingType(kWebNavigationTypeBackForward);
  EXPECT_EQ(returned_type, V8NavigationTimingType::Enum::kBackForward);

  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);
  returned_type =
      GetNavigationTimingType(kWebNavigationTypeFormResubmittedBackForward);
  EXPECT_EQ(returned_type, V8NavigationTimingType::Enum::kBackForward);

  returned_type =
      GetNavigationTimingType(kWebNavigationTypeFormResubmittedReload);
  EXPECT_EQ(returned_type, V8NavigationTimingType::Enum::kReload);

  returned_type = GetNavigationTimingType(kWebNavigationTypeRestore);
  EXPECT_EQ(returned_type, V8NavigationTimingType::Enum::kBackForward);
}

TEST_F(PerformanceNavigationTimingTest, NavigationTimingDataMatchesToJSON) {
  ScopedServiceWorkerStaticRouterTimingInfoForTest router_timing(true);
  ScopedServiceWorkerStaticRouterTimingRouterSourceFieldsForTest
      router_source_keys(true);
  ScopedBackForwardCacheNotRestoredReasonsForTest not_restored_reasons(true);
  ScopedResourceTimingInitiatorForTest initiator_url(true);

  PerformanceNavigationTiming* entry = MakeEntryWithDistinctValues();
  ExpectDataMatchesToJSON(entry);

  // The comparison above covered the optional fields rather than skipping
  // them.
  mojom::blink::PerformanceNavigationTimingDataPtr data =
      entry->ToNavigationTimingData();
  ASSERT_TRUE(data->resource->worker_router_timing);
  EXPECT_EQ(data->resource->initiator_url,
            KURL("https://example.com/referrer"));
  ASSERT_TRUE(data->not_restored_reasons);
  EXPECT_TRUE(data->confidence);
}

TEST_F(PerformanceNavigationTimingTest,
       NavigationTimingDataOmitsKeysOfDisabledFeatures) {
  ScopedServiceWorkerStaticRouterTimingInfoForTest router_timing(false);
  ScopedServiceWorkerStaticRouterTimingRouterSourceFieldsForTest
      router_source_keys(false);
  ScopedBackForwardCacheNotRestoredReasonsForTest not_restored_reasons(false);
  ScopedResourceTimingInitiatorForTest initiator_url(false);

  PerformanceNavigationTiming* entry = MakeEntryWithDistinctValues();
  ExpectDataMatchesToJSON(entry);

  mojom::blink::PerformanceNavigationTimingDataPtr data =
      entry->ToNavigationTimingData();
  EXPECT_FALSE(data->resource->worker_router_timing);
  EXPECT_EQ(data->resource->initiator_url, std::nullopt);
  EXPECT_FALSE(data->not_restored_reasons);
}

// A valid page can nest up to 1000 frames; truncating `NotRestoredReasons`
// children at depth 48 keeps the payload within Mojo and JSON nesting limits.
TEST_F(PerformanceNavigationTimingTest,
       NavigationTimingDataTruncatesDeepNotRestoredReasons) {
  ScopedBackForwardCacheNotRestoredReasonsForTest not_restored_reasons(true);

  auto current = mojom::blink::BackForwardCacheNotRestoredReasons::New();
  current->same_origin_details =
      mojom::blink::SameOriginBfcacheNotRestoredDetails::New();
  current->same_origin_details->url = KURL("https://example.com/leaf");
  for (int i = 0; i < 60; ++i) {
    auto parent = mojom::blink::BackForwardCacheNotRestoredReasons::New();
    parent->same_origin_details =
        mojom::blink::SameOriginBfcacheNotRestoredDetails::New();
    parent->same_origin_details->url = KURL("https://example.com/frame");
    parent->same_origin_details->children.push_back(std::move(current));
    current = std::move(parent);
  }
  GetFrame().SetNotRestoredReasons(std::move(current));

  PerformanceNavigationTiming* entry =
      MakeEntry(mojom::blink::ResourceTimingInfo::New());
  mojom::blink::PerformanceNavigationTimingDataPtr data =
      entry->ToNavigationTimingData();
  ASSERT_TRUE(data->not_restored_reasons);

  uint32_t observed_depth = 0;
  const mojom::blink::NotRestoredReasonsData* node =
      data->not_restored_reasons.get();
  while (node->children.has_value() && !node->children->empty()) {
    ASSERT_EQ(node->children->size(), 1u);
    node = (*node->children)[0].get();
    ++observed_depth;
  }
  EXPECT_EQ(observed_depth, mojom::blink::kMaxNotRestoredReasonsDepth);
  EXPECT_THAT(node->children, testing::Optional(testing::IsEmpty()));

  Vector<uint8_t> bytes =
      mojom::blink::PerformanceNavigationTimingData::Serialize(&data);
  mojom::blink::PerformanceNavigationTimingDataPtr copy;
  ASSERT_TRUE(
      mojom::blink::PerformanceNavigationTimingData::Deserialize(bytes, &copy));
  EXPECT_EQ(copy, data);
}

// An entry with no timing details has null strings and no optional values.
// Script reads the null strings as "".
TEST_F(PerformanceNavigationTimingTest,
       NavigationTimingDataOfEntryWithoutDetails) {
  ScopedServiceWorkerStaticRouterTimingInfoForTest router_timing(true);
  ScopedBackForwardCacheNotRestoredReasonsForTest not_restored_reasons(true);
  ScopedResourceTimingInitiatorForTest initiator_url(true);

  PerformanceNavigationTiming* entry =
      MakeEntry(mojom::blink::ResourceTimingInfo::New());
  ExpectDataMatchesToJSON(entry);

  mojom::blink::PerformanceNavigationTimingDataPtr data =
      entry->ToNavigationTimingData();
  EXPECT_EQ(data->entry->name, "");
  ASSERT_TRUE(data->resource->worker_router_timing);
  EXPECT_EQ(data->resource->worker_router_timing->matched_source_type,
            std::nullopt);
  EXPECT_EQ(data->resource->worker_router_timing->final_source_type,
            std::nullopt);
  EXPECT_EQ(data->resource->initiator_url, KURL(g_empty_string));
  EXPECT_FALSE(data->not_restored_reasons);
  EXPECT_FALSE(data->confidence);
}

}  // namespace blink
