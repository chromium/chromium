// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/web_request/extension_web_request_event_router.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/adapters.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_request_id.h"
#include "content/public/common/child_process_id_util.h"
#include "content/public/test/mock_render_process_host.h"
#include "extensions/browser/api/declarative_net_request/rules_monitor_service.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/api/web_request/web_request_api.h"
#include "extensions/browser/api/web_request/web_request_api_constants.h"
#include "extensions/browser/api/web_request/web_request_info.h"
#include "extensions/browser/api/web_request/web_request_proxying_url_loader_factory.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_navigation_ui_data.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extensions_test.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/process_manager_observer.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/service_worker/worker_id.h"
#include "extensions/browser/test_event_router.h"
#include "extensions/common/api/web_request.h"
#include "extensions/common/api/web_request/web_request_resource_type.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/mojom/web_request_host.mojom.h"
#include "extensions/common/url_pattern.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/base/auth.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/cache_storage_side_data_writer.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/throttling_url_loader.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_database.mojom.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

using extension_web_request_api_helpers::ExtraInfoSpec;
using RequestFilter = WebRequestEventRouter::RequestFilter;

::testing::AssertionResult AreFiltersEqual(
    const RequestFilter& value,
    const RequestFilter& expected_value) {
  if (value.tab_id != expected_value.tab_id) {
    return ::testing::AssertionFailure()
           << "tab_id mismatch.\n  Expected: " << expected_value.tab_id
           << "\n  Actual:   " << value.tab_id;
  }

  if (value.window_id != expected_value.window_id) {
    return ::testing::AssertionFailure()
           << "window_id mismatch.\n  Expected: " << expected_value.window_id
           << "\n  Actual:   " << value.window_id;
  }

  if (value.types != expected_value.types) {
    return ::testing::AssertionFailure() << "types mismatch.";
  }

  if (value.urls != expected_value.urls) {
    return ::testing::AssertionFailure()
           << "URLPatternSet mismatch.\n  Expected: " << expected_value.urls
           << "\n  Actual:   " << value.urls;
  }

  return ::testing::AssertionSuccess();
}

class WebRequestEventRouterTest : public testing::Test {
 protected:
  // Helper to easily create a `URLPattern`.
  URLPattern CreatePattern(const std::string& pattern_str) {
    URLPattern pattern(kWebRequestFilterValidSchemes);
    EXPECT_EQ(URLPattern::ParseResult::kSuccess, pattern.Parse(pattern_str))
        << "Failed to parse pattern: " << pattern_str;
    return pattern;
  }

  // Helper to test the serialization and deserialization round trip.
  void TestRoundTrip(const RequestFilter& original) {
    base::DictValue serialized = original.ToValue();

    RequestFilter deserialized;
    std::string error;
    ASSERT_TRUE(deserialized.InitFromValue(serialized, &error))
        << "Deserialization failed with error: " << error;
    EXPECT_TRUE(error.empty());

    EXPECT_TRUE(AreFiltersEqual(deserialized, original));
  }
};

}  // namespace

// Test serialization and deserialization of an empty filter.
TEST_F(WebRequestEventRouterTest, RequestFilter_Empty) {
  RequestFilter filter;

  // An empty filter should serialize to {"urls": []} because `ToValue()`
  // ensures the "urls" key is present.
  base::DictValue expected = base::test::ParseJsonDict(R"({"urls": []})");
  EXPECT_EQ(expected, filter.ToValue());

  TestRoundTrip(filter);
}

// Test serialization and deserialization with only URLs.
TEST_F(WebRequestEventRouterTest, RequestFilter_UrlsOnly) {
  RequestFilter filter;
  filter.urls.AddPattern(CreatePattern("http://example.com/foo*"));
  filter.urls.AddPattern(CreatePattern("*://www.google.com/*"));

  // The order in the serialized list depends on the internal ordering
  // of `URLPattern` (lexicographical sort of the pattern string).
  base::DictValue expected = base::test::ParseJsonDict(R"({
    "urls": [
      "*://www.google.com/*",
      "http://example.com/foo*"
    ]
  })");

  EXPECT_EQ(expected, filter.ToValue());
  TestRoundTrip(filter);
}

// Test serialization and deserialization with resource types.
TEST_F(WebRequestEventRouterTest, RequestFilter_Types) {
  RequestFilter filter;
  filter.types.push_back(WebRequestResourceType::SCRIPT);
  filter.types.push_back(WebRequestResourceType::XHR);
  filter.types.push_back(WebRequestResourceType::MAIN_FRAME);
  filter.types.push_back(WebRequestResourceType::WEB_SOCKET);

  // NOTE: "urls": [] is always added by `ToValue()`.
  base::DictValue expected = base::test::ParseJsonDict(R"({
    "urls": [],
    "types": ["script", "xmlhttprequest", "main_frame", "websocket"]
  })");

  EXPECT_EQ(expected, filter.ToValue());
  TestRoundTrip(filter);
}

// Test serialization and deserialization with IDs.
TEST_F(WebRequestEventRouterTest, RequestFilter_Ids) {
  RequestFilter filter;
  filter.tab_id = 42;
  filter.window_id = 101;

  // NOTE: "urls": [] is always added by `ToValue()`.
  base::DictValue expected = base::test::ParseJsonDict(R"({
    "urls": [],
    "tabId": 42,
    "windowId": 101
  })");

  EXPECT_EQ(expected, filter.ToValue());
  TestRoundTrip(filter);
}

// Test a fully populated filter.
TEST_F(WebRequestEventRouterTest, RequestFilter_Full) {
  RequestFilter filter;
  filter.urls.AddPattern(CreatePattern("https://www.google.com/*"));
  filter.types.push_back(WebRequestResourceType::IMAGE);
  filter.types.push_back(WebRequestResourceType::STYLESHEET);
  filter.tab_id = 42;
  filter.window_id = 101;

  base::DictValue expected = base::test::ParseJsonDict(R"({
    "urls": ["https://www.google.com/*"],
    "types": ["image", "stylesheet"],
    "tabId": 42,
    "windowId": 101
  })");

  EXPECT_EQ(expected, filter.ToValue());
  TestRoundTrip(filter);
}

// Test deserialization failure due to an invalid URL pattern.
TEST_F(WebRequestEventRouterTest, RequestFilter_DeserializeInvalidUrl) {
  base::DictValue input = base::test::ParseJsonDict(R"({
    "urls": ["http://example.com/*", ":::invalid:::"]
  })");

  RequestFilter filter;
  std::string error;
  EXPECT_FALSE(filter.InitFromValue(input, &error));
  EXPECT_EQ("':::invalid:::' is not a valid URL pattern.", error);
}

// Test deserialization failure due to an invalid resource type string.
TEST_F(WebRequestEventRouterTest, RequestFilter_DeserializeInvalidType) {
  base::DictValue input = base::test::ParseJsonDict(R"({
    "urls": [],
    "types": ["script", "bad_type"]
  })");

  RequestFilter filter;
  std::string error;
  EXPECT_FALSE(filter.InitFromValue(input, &error));
}

// Test deserialization failure due to incorrect data types for fields.
TEST_F(WebRequestEventRouterTest, RequestFilter_DeserializeWrongDataType) {
  RequestFilter filter;
  std::string error;

  // Case 1: "urls" is not a list.
  base::DictValue input_urls =
      base::test::ParseJsonDict(R"({"urls": "string"})");
  EXPECT_FALSE(filter.InitFromValue(input_urls, &error));

  // Case 2: "types" is not a list.
  base::DictValue input_types =
      base::test::ParseJsonDict(R"({"urls":[], "types": 123})");
  EXPECT_FALSE(filter.InitFromValue(input_types, &error));

  // Case 3: "tabId" is not an int.
  base::DictValue input_tabid =
      base::test::ParseJsonDict(R"({"urls":[], "tabId": "string"})");
  EXPECT_FALSE(filter.InitFromValue(input_tabid, &error));

  // Case 4: "windowId" is not an int.
  base::DictValue input_windowid =
      base::test::ParseJsonDict(R"({"urls":[], "windowId": "string"})");
  EXPECT_FALSE(filter.InitFromValue(input_windowid, &error));
}

// Test deserialization behavior when "urls" is missing.
TEST_F(WebRequestEventRouterTest, RequestFilter_DeserializeMissingUrls) {
  RequestFilter filter;
  std::string error;

  // Case 1: Empty dictionary.
  base::DictValue input_empty = base::test::ParseJsonDict(R"({})");
  EXPECT_FALSE(filter.InitFromValue(input_empty, &error));

  // Case 2: Dictionary with other keys but missing "urls".
  base::DictValue input_missing =
      base::test::ParseJsonDict(R"({"types": ["script"]})");
  RequestFilter filter_missing;
  EXPECT_FALSE(filter_missing.InitFromValue(input_missing, &error));
}

namespace {

// Captures the events that `WebRequestEventRouter` dispatches to its targets
// through the extension-scoped EventRouter, instead of delivering them to a
// renderer. Tests inspect the captured events and run their completion
// callbacks.
class CapturingEventRouter : public TestEventRouter {
 public:
  explicit CapturingEventRouter(content::BrowserContext* context)
      : TestEventRouter(context) {}

  // TestEventRouter:
  void DispatchEventToExtension(const ExtensionId& extension_id,
                                std::unique_ptr<Event> event) override {
    events_.push_back(std::move(event));
  }

  std::vector<std::unique_ptr<Event>>& events() { return events_; }

 private:
  std::vector<std::unique_ptr<Event>> events_;
};

// Builds a browser-initiated main-frame navigation request.
std::unique_ptr<WebRequestInfo> CreateRequest(uint64_t request_id) {
  WebRequestInfoInitParams params;
  params.id = request_id;
  params.url = GURL("http://example.com/");
  params.method = "GET";
  params.is_navigation_request = true;
  params.web_request_type = WebRequestResourceType::MAIN_FRAME;
  params.is_async = true;
  auto request = std::make_unique<WebRequestInfo>(std::move(params));
  request->dnr_actions.emplace();
  return request;
}

class WebRequestEventRouterContextDispatchTest : public ExtensionsTest {
 public:
  static constexpr const char* kExtensionName = "Test Extension";
  static constexpr const char* kEventName =
      extension_web_request_api_constants::kOnBeforeSendHeadersEvent;
  static constexpr int kWorkerThreadId = 12;
  static constexpr int64_t kServiceWorkerVersionId = 7;

  void SetUp() override {
    ExtensionsTest::SetUp();
    event_router_ =
        CreateAndUseTestEventRouter<CapturingEventRouter>(browser_context());
    render_process_host_ =
        std::make_unique<content::MockRenderProcessHost>(browser_context());

    extension_ = BuildExtension();
    ExtensionRegistry::Get(browser_context())->AddEnabled(extension_);
    ProcessMap::Get(browser_context())
        ->Insert(extension_->id(), render_process_host_->GetID());

    WebRequestEventRouter::BindForRenderer(
        render_process_host_->GetID(),
        web_request_host_.BindNewEndpointAndPassDedicatedReceiver());
  }

  void TearDown() override {
    web_request_host_.reset();
    event_router_ = nullptr;
    render_process_host_.reset();
    ExtensionsTest::TearDown();
  }

 protected:
  // Builds the extension under test. Subclasses override this to change the
  // manifest.
  virtual scoped_refptr<const Extension> BuildExtension() {
    return ExtensionBuilder(kExtensionName)
        .AddHostPermission("<all_urls>")
        .Build();
  }

  WebRequestEventRouter* router() {
    return WebRequestEventRouter::Get(browser_context());
  }

  int process_id() { return render_process_host_->GetID().GetUnsafeValue(); }

  content::MockRenderProcessHost* process() {
    return render_process_host_.get();
  }

  const ExtensionId& extension_id() { return extension_->id(); }

  size_t GetListenerCount() {
    return router()->GetListenerCountForTesting(browser_context(), kEventName);
  }

  bool AddListener(const std::string& url_pattern,
                   int extra_info_spec = 0,
                   bool is_lazy = false,
                   const std::string& event_name = kEventName) {
    int render_process_id = is_lazy ? -1 : process_id();
    int worker_thread_id = is_lazy ? kMainThreadId : kWorkerThreadId;
    int64_t service_worker_version_id =
        is_lazy ? blink::mojom::kInvalidServiceWorkerVersionId
                : kServiceWorkerVersionId;
    return router()->AddEventListener(
        browser_context(), extension_id(), kExtensionName, event_name,
        MakeFilter(url_pattern), extra_info_spec, render_process_id,
        /*web_view_instance_id=*/0, worker_thread_id, service_worker_version_id,
        is_lazy);
  }

  void RemoveListener(const std::string& url_pattern, int extra_info_spec = 0) {
    router()->RemoveLazyListenerForTesting(browser_context(), extension_id(),
                                           kEventName, MakeFilter(url_pattern),
                                           extra_info_spec);
  }

  bool AddWebViewListener(const std::string& url_pattern,
                          int web_view_instance_id,
                          int extra_info_spec = 0) {
    return router()->AddEventListener(
        browser_context(), extension_id(), kExtensionName, kEventName,
        MakeFilter(url_pattern), extra_info_spec, process_id(),
        web_view_instance_id, kMainThreadId,
        blink::mojom::kInvalidServiceWorkerVersionId, /*is_lazy=*/false);
  }

  void RemoveWebViewListener(const std::string& url_pattern,
                             int web_view_instance_id,
                             int extra_info_spec = 0) {
    router()->UpdateActiveListenerForTesting(
        browser_context(), WebRequestEventRouter::ListenerUpdateType::kRemove,
        extension_id(), kEventName, render_process_host_->GetID(),
        kMainThreadId, blink::mojom::kInvalidServiceWorkerVersionId,
        MakeFilter(url_pattern), extra_info_spec, web_view_instance_id);
  }

  std::vector<std::unique_ptr<Event>>& dispatched_events() {
    return event_router_->events();
  }

  // The concrete identity of the active listener that `AddListener()`
  // registers.
  Event::DispatchTarget ActiveDispatchTarget() {
    return {render_process_host_->GetID(), kWorkerThreadId,
            kServiceWorkerVersionId};
  }

  // Starts the blocking "onBeforeSendHeaders" stage.
  int StartOnBeforeSendHeaders(const WebRequestInfo* request) {
    return router()->OnBeforeSendHeaders(
        browser_context(), request,
        base::BindLambdaForTesting(
            [this](const std::set<std::string>& removed_headers,
                   const std::set<std::string>& set_headers, int error_code) {
              removed_headers_ = removed_headers;
              set_headers_ = set_headers;
              result_ = error_code;
            }),
        &headers_);
  }

  // Simulates one blocking listener response from the target, delivered under
  // the target's concrete identity. A woken lazy context also responds with
  // concrete IDs.
  void RespondWithCancel(uint64_t request_id,
                         const std::string& event_name = kEventName) {
    WebRequestEventRouter::EventResponse response(extension_id(),
                                                  base::Time::Now());
    response.cancel = true;
    router()->OnEventHandledForTarget(
        browser_context(), extension_id(), event_name, request_id,
        render_process_host_->GetID(), /*web_view_instance_id=*/0,
        kWorkerThreadId, kServiceWorkerVersionId, ExtraInfoSpec::BLOCKING,
        response);
  }

  // Simulates the target's completion signal, sent after all matching
  // listeners in the context have run.
  void FinishHandling(uint64_t request_id,
                      const std::string& event_name = kEventName) {
    web_request_host_->EventHandlingDone(
        extension_id(), event_name, request_id, /*web_view_instance_id=*/0,
        kWorkerThreadId, kServiceWorkerVersionId);
    web_request_host_.FlushForTesting();
  }

  // Fires the worker-stop teardown signal, as the ProcessManager would when the
  // worker stops.
  void SimulateWorkerStopped() {
    static_cast<ProcessManagerObserver*>(router())
        ->OnStoppedTrackingServiceWorkerInstance(
            *browser_context(),
            WorkerId(extension_id(), render_process_host_->GetID(),
                     kServiceWorkerVersionId, kWorkerThreadId));
  }

  mojo::AssociatedRemote<mojom::WebRequestHost> web_request_host_;
  net::HttpRequestHeaders headers_;
  std::optional<int> result_;
  std::set<std::string> removed_headers_;
  std::set<std::string> set_headers_;

 private:
  RequestFilter MakeFilter(const std::string& url_pattern) {
    RequestFilter filter;
    filter.urls.AddPattern(
        URLPattern(kWebRequestFilterValidSchemes, url_pattern));
    return filter;
  }

  ExtensionsAPIClient api_client_;
  raw_ptr<CapturingEventRouter> event_router_ = nullptr;
  std::unique_ptr<content::MockRenderProcessHost> render_process_host_;
  scoped_refptr<const Extension> extension_;
};

// Must be listed as a base struct before `ExtensionsTest` so
// `ScopedFeatureList` is initialized before `BrowserTaskEnvironment` starts
// `ThreadPool` worker threads and reset after `~ExtensionsTest()` joins them.
struct WithNavigationResponseTaskRunnerFeature {
  explicit WithNavigationResponseTaskRunnerFeature(bool enabled) {
    feature_list_.InitWithFeatureState(
        extensions_features::kWebRequestProxyNavigationResponseTaskRunner,
        enabled);
  }
  base::test::ScopedFeatureList feature_list_;
};

struct WithMoveResponseFeature {
  explicit WithMoveResponseFeature(bool enabled) {
    feature_list_.InitWithFeatureState(
        extensions_features::kWebRequestProxyMoveResponse, enabled);
  }
  base::test::ScopedFeatureList feature_list_;
};

class WebRequestEventRouterNavigationTaskRunnerTest
    : private WithNavigationResponseTaskRunnerFeature,
      private WithMoveResponseFeature,
      public WebRequestEventRouterContextDispatchTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  WebRequestEventRouterNavigationTaskRunnerTest()
      : WithNavigationResponseTaskRunnerFeature(std::get<0>(GetParam())),
        WithMoveResponseFeature(std::get<1>(GetParam())) {}

  bool navigation_task_runner_enabled() const {
    return std::get<0>(GetParam());
  }
};

// Runs pending tasks on `runner` without overriding
// `SequencedTaskRunner::GetCurrentDefault()`, matching production UI thread
// `SequenceManager` behavior where non-default task queues (such as
// `BrowserTaskType::kNavigationNetworkResponse`) leave `GetCurrentDefault()`
// pointing to the default UI task queue.
void RunPendingTasksKeepingDefaultRunner(base::TestSimpleTaskRunner& runner) {
  while (runner.HasPendingTask()) {
    for (auto& pending_task : runner.TakePendingTasks()) {
      std::move(pending_task.task).Run();
    }
  }
}

// Returns true if `events` contains an `onResponseStarted` event whose
// `responseHeaders` list includes `(header_name, header_value)`.
bool HasResponseStartedHeader(const std::vector<std::unique_ptr<Event>>& events,
                              std::string_view header_name,
                              std::string_view header_value) {
  for (const auto& event : events) {
    if (event->event_name !=
            extension_web_request_api_constants::kOnResponseStartedEvent ||
        event->args().empty() || !event->args()[0].is_dict()) {
      continue;
    }
    const base::ListValue* headers =
        event->args()[0].GetDict().FindList("responseHeaders");
    if (!headers) {
      continue;
    }
    for (const base::Value& entry : *headers) {
      if (!entry.is_dict()) {
        continue;
      }
      const std::string* name = entry.GetDict().FindString("name");
      const std::string* value = entry.GetDict().FindString("value");
      if (name && value && *name == header_name && *value == header_value) {
        return true;
      }
    }
  }
  return false;
}

// Finds the parsed `requestId` from the most recent event in `events` matching
// `event_name` and `url`.
std::optional<uint64_t> FindDispatchedEventRequestId(
    const std::vector<std::unique_ptr<Event>>& events,
    std::string_view event_name,
    const GURL& url) {
  for (const auto& event : base::Reversed(events)) {
    if (event->event_name != event_name || event->args().empty() ||
        !event->args()[0].is_dict()) {
      continue;
    }
    const base::DictValue& details = event->args()[0].GetDict();
    std::optional<std::string_view> event_url = details.FindStr("url");
    std::optional<std::string_view> request_id_str =
        details.FindStr("requestId");
    uint64_t request_id = 0;
    if (event_url && *event_url == url.spec() && request_id_str &&
        base::StringToUint64(*request_id_str, &request_id)) {
      return request_id;
    }
  }
  return std::nullopt;
}

}  // namespace

// Multiple listeners for the same event from the same context are
// distinguished by their (filter, extra_info_spec) pair; an exact duplicate is
// rejected.
TEST_F(WebRequestEventRouterContextDispatchTest, RegistrationIdentity) {
  EXPECT_TRUE(AddListener("http://example.com/*"));
  EXPECT_EQ(1u, GetListenerCount());

  // An exact duplicate (same filter and spec) is rejected.
  EXPECT_FALSE(AddListener("http://example.com/*"));
  EXPECT_EQ(1u, GetListenerCount());

  // Same filter with a different spec is a distinct registration.
  EXPECT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));
  EXPECT_EQ(2u, GetListenerCount());

  // A different filter is a distinct registration.
  EXPECT_TRUE(AddListener("http://other.example/*"));
  EXPECT_EQ(3u, GetListenerCount());
}

// Listeners registered under a sub-event name (e.g.
// "webRequest.onBeforeSendHeaders/1") are rejected.
TEST_F(WebRequestEventRouterContextDispatchTest,
       RegistrationRejectsSubEventName) {
  const std::string sub_event_name = std::string(kEventName) + "/1";
  EXPECT_FALSE(AddListener("http://example.com/*", /*extra_info_spec=*/0,
                           /*is_lazy=*/false, sub_event_name));
  EXPECT_FALSE(AddListener("http://example.com/*", /*extra_info_spec=*/0,
                           /*is_lazy=*/true, sub_event_name));
  EXPECT_EQ(0u, GetListenerCount());
  EXPECT_EQ(0u, router()->GetInactiveListenerCountForTesting(browser_context(),
                                                             kEventName));
}

// Removing a listener and re-adding an identical one. Removals are processed
// synchronously (see `WebRequestAPI::OnListenerRemoved()`), so the re-add is
// processed after the removal and registers fresh.
TEST_F(WebRequestEventRouterContextDispatchTest, RemoveThenReAddListener) {
  ASSERT_TRUE(AddListener("http://example.com/*"));
  ASSERT_EQ(1u, GetListenerCount());

  // The removal runs synchronously at notification time...
  RemoveListener("http://example.com/*");
  EXPECT_EQ(0u, GetListenerCount());

  // ...so the re-add of an identical listener registers fresh.
  ASSERT_TRUE(AddListener("http://example.com/*"));
  EXPECT_EQ(1u, GetListenerCount());
}

// Removing a listener only removes the registration matching the provided
// (filter, extra_info_spec) pair.
TEST_F(WebRequestEventRouterContextDispatchTest, RemovalNarrowedByFilter) {
  ASSERT_TRUE(AddListener("http://example.com/*"));
  ASSERT_TRUE(AddListener("http://other.example/*", ExtraInfoSpec::BLOCKING));
  ASSERT_EQ(2u, GetListenerCount());

  // Removing with a non-matching spec is a no-op.
  RemoveListener("http://example.com/*", ExtraInfoSpec::BLOCKING);
  EXPECT_EQ(2u, GetListenerCount());

  // Removing with the matching (filter, spec) removes exactly one.
  RemoveListener("http://example.com/*");
  EXPECT_EQ(1u, GetListenerCount());

  RemoveListener("http://other.example/*", ExtraInfoSpec::BLOCKING);
  EXPECT_EQ(0u, GetListenerCount());
}

// Under the same event name, two webviews of one embedder process can hold
// identical registrations, distinguished only by their `web_view_instance_id`.
TEST_F(WebRequestEventRouterContextDispatchTest,
       WebViewRemovalNarrowedByInstanceId) {
  ASSERT_TRUE(
      AddWebViewListener("http://example.com/*", /*web_view_instance_id=*/1));
  ASSERT_TRUE(
      AddWebViewListener("http://example.com/*", /*web_view_instance_id=*/2));
  EXPECT_EQ(2u, GetListenerCount());

  // An exact duplicate for the same webview is rejected.
  EXPECT_FALSE(
      AddWebViewListener("http://example.com/*", /*web_view_instance_id=*/1));
  EXPECT_EQ(2u, GetListenerCount());

  // Removing webview 1's registration keeps webview 2's identical one.
  RemoveWebViewListener("http://example.com/*", /*web_view_instance_id=*/1);
  EXPECT_EQ(1u, GetListenerCount());

  // Repeating the removal is a no-op.
  RemoveWebViewListener("http://example.com/*", /*web_view_instance_id=*/1);
  EXPECT_EQ(1u, GetListenerCount());

  RemoveWebViewListener("http://example.com/*", /*web_view_instance_id=*/2);
  EXPECT_EQ(0u, GetListenerCount());
}

// Verifies that when a service worker wakes up and activates one of its lazy
// listeners, sibling lazy registrations for the same event
// ("onBeforeSendHeaders") are preserved, since they represent distinct, valid
// listeners.
TEST_F(WebRequestEventRouterContextDispatchTest,
       LazyActivationKeepsSiblingRegistrations) {
  // Simulate an extension with two distinct lazy registrations.
  ASSERT_TRUE(AddListener("http://example.com/*", 0, /*is_lazy=*/true));
  ASSERT_TRUE(AddListener("http://other.example/*", ExtraInfoSpec::BLOCKING,
                          /*is_lazy=*/true));
  EXPECT_EQ(2u, router()->GetInactiveListenerCountForTesting(browser_context(),
                                                             kEventName));

  // Simulate a service worker activating only one of its listeners.
  ASSERT_TRUE(AddListener("http://example.com/*"));

  // Verify that one listener transitioned to active, while its sibling remains
  // lazy.
  EXPECT_EQ(1u, GetListenerCount());
  EXPECT_EQ(1u, router()->GetInactiveListenerCountForTesting(browser_context(),
                                                             kEventName));
}

// A response resolves an active dispatch target.
TEST_F(WebRequestEventRouterContextDispatchTest,
       ActiveTargetResolvedByResponse) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  // The blocking listener makes its target a blocking source, so the request
  // must wait for the target's resolution.
  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING, StartOnBeforeSendHeaders(request.get()));

  // The target receives one event, addressed to the listener's concrete
  // renderer identity.
  ASSERT_EQ(1u, dispatched_events().size());
  const Event& event = *dispatched_events()[0];
  EXPECT_EQ(kEventName, event.event_name);
  ASSERT_TRUE(event.restrict_to_dispatch_target.has_value());
  EXPECT_EQ(ActiveDispatchTarget(), *event.restrict_to_dispatch_target);

  // A listener response only records a delta. Other matching listeners in the
  // context may still be running, so the target stays pending and the request
  // stays blocked.
  RespondWithCancel(request->id);
  EXPECT_FALSE(result_.has_value());

  // The completion signal resolves the target: the recorded cancel applies
  // and the request unblocks.
  FinishHandling(request->id);
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, *result_);
}

// A lazy dispatch target wakes up, and its concrete response resolves it.
TEST_F(WebRequestEventRouterContextDispatchTest,
       LazyTargetResolvedByConcreteResponse) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING,
                          /*is_lazy=*/true));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING, StartOnBeforeSendHeaders(request.get()));

  // A stopped context has no renderer identity at dispatch time, so the event
  // goes out under the target's lazy key. This dispatch is what wakes the
  // context.
  ASSERT_EQ(1u, dispatched_events().size());
  const Event& event = *dispatched_events()[0];
  ASSERT_TRUE(event.restrict_to_dispatch_target.has_value());
  EXPECT_TRUE(event.restrict_to_dispatch_target->IsLazy());

  // The woken context responds under its concrete identity, which never
  // equals the lazy key the pending target was recorded under. The response
  // lookup must fall back to the pending lazy entry, and must not resolve it
  // yet.
  RespondWithCancel(request->id);
  EXPECT_FALSE(result_.has_value());

  // The completion signal, also under the concrete identity, resolves the
  // lazy target and applies the recorded cancel.
  FinishHandling(request->id);
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, *result_);
}

// A lazy dispatch target whose context cannot start resolves empty.
TEST_F(WebRequestEventRouterContextDispatchTest,
       LazyTargetCannotStartResolvesEmpty) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING,
                          /*is_lazy=*/true));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING, StartOnBeforeSendHeaders(request.get()));

  // A blocking target's event must carry a cannot-dispatch callback; without
  // it, a failed dispatch would block the request forever.
  ASSERT_EQ(1u, dispatched_events().size());
  const Event& event = *dispatched_events()[0];
  ASSERT_TRUE(event.cannot_dispatch_callback);

  // Simulate EventRouter reporting the failed dispatch.
  event.cannot_dispatch_callback.Run();

  // The target resolves with no response deltas: the request unblocks and
  // proceeds unmodified.
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::OK, *result_);
  EXPECT_TRUE(removed_headers_.empty());
  EXPECT_TRUE(set_headers_.empty());
}

// Stopping the extension's service worker resolves the pending targets
// recorded under the worker's concrete identity.
TEST_F(WebRequestEventRouterContextDispatchTest, WorkerStopResolvesTarget) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING, StartOnBeforeSendHeaders(request.get()));

  // The worker stops before responding; the target resolves with no responses
  // and the request proceeds unmodified.
  SimulateWorkerStopped();
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::OK, *result_);

  // A late response from the stopped worker (e.g. still in flight when the
  // stop was processed) is ignored.
  RespondWithCancel(request->id);
  FinishHandling(request->id);
  EXPECT_EQ(net::OK, *result_);
}

// Stopping the extension's service worker also resolves a pending target
// still recorded under the extension's lazy key.
TEST_F(WebRequestEventRouterContextDispatchTest, WorkerStopResolvesLazyTarget) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING,
                          /*is_lazy=*/true));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING, StartOnBeforeSendHeaders(request.get()));

  // The woken worker dies before re-registering or responding. The stop
  // signal resolves the lazy target synchronously, before any queued
  // dispatch-failure fallback gets a chance to run.
  SimulateWorkerStopped();
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::OK, *result_);
}

// A render process going away resolves every pending target it hosts.
TEST_F(WebRequestEventRouterContextDispatchTest, ProcessExitResolvesTarget) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING, StartOnBeforeSendHeaders(request.get()));

  process()->SimulateCrash();
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::OK, *result_);
}

// Tests that when a request matches both a started worker's concrete identity
// and a lazy listener for the same extension (e.g. while a service worker is
// in the middle of executing its top-level script), the targets are folded
// into a single dispatch.
TEST_F(WebRequestEventRouterContextDispatchTest,
       LazyGroupFoldsIntoStartedWorker) {
  // Register a concrete listener for the active worker.
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));
  // Simulate mid-startup: a second listener remains under the lazy key.
  ASSERT_TRUE(AddListener("http://*/*", ExtraInfoSpec::BLOCKING,
                          /*is_lazy=*/true));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING, StartOnBeforeSendHeaders(request.get()));

  // Verify only 1 event was dispatched to the concrete target.
  ASSERT_EQ(1u, dispatched_events().size());
  const Event& event = *dispatched_events()[0];
  ASSERT_TRUE(event.restrict_to_dispatch_target.has_value());
  EXPECT_EQ(ActiveDispatchTarget(), *event.restrict_to_dispatch_target);

  RespondWithCancel(request->id);
  EXPECT_FALSE(result_.has_value());

  // Verify one completion signal unblocks the request. Without folding,
  // a dangling lazy target would leave the request blocked after this call.
  FinishHandling(request->id);
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, *result_);
}

// A valid completion signal is accepted. A null extension id is valid for
// webview embedders.
TEST_F(WebRequestEventRouterContextDispatchTest, EventHandlingDoneValid) {
  web_request_host_->EventHandlingDone(
      extension_id(), kEventName, /*request_id=*/1, /*web_view_instance_id=*/0,
      kWorkerThreadId, kServiceWorkerVersionId);
  web_request_host_->EventHandlingDone(
      std::nullopt, kEventName, /*request_id=*/1, /*web_view_instance_id=*/7,
      kMainThreadId, blink::mojom::kInvalidServiceWorkerVersionId);
  web_request_host_.FlushForTesting();
  EXPECT_EQ(0, process()->bad_msg_count());
}

// The browser rejects a null extension id when web_view_instance_id is zero
// (i.e. not a webview target).
TEST_F(WebRequestEventRouterContextDispatchTest,
       EventHandlingDoneRejectsNullExtensionIdForNonWebView) {
  web_request_host_->EventHandlingDone(
      std::nullopt, kEventName, /*request_id=*/1, /*web_view_instance_id=*/0,
      kWorkerThreadId, kServiceWorkerVersionId);
  web_request_host_.FlushForTesting();
  EXPECT_EQ(1, process()->bad_msg_count());
}

// The browser accepts the completion signal over WebRequestHost only from a
// process that hosts the claimed extension.
TEST_F(WebRequestEventRouterContextDispatchTest,
       EventHandlingDoneRejectsForeignExtension) {
  web_request_host_->EventHandlingDone(
      ExtensionId(32, 'b'), kEventName, /*request_id=*/1,
      /*web_view_instance_id=*/0, kWorkerThreadId, kServiceWorkerVersionId);
  web_request_host_.FlushForTesting();
  EXPECT_EQ(1, process()->bad_msg_count());
}

// The browser rejects a completion signal when a sub-event name is passed.
TEST_F(WebRequestEventRouterContextDispatchTest,
       EventHandlingDoneRejectsSubEventName) {
  web_request_host_->EventHandlingDone(
      extension_id(), std::string(kEventName) + "/1", /*request_id=*/1,
      /*web_view_instance_id=*/0, kWorkerThreadId, kServiceWorkerVersionId);
  web_request_host_.FlushForTesting();
  EXPECT_EQ(1, process()->bad_msg_count());
}

// Registers listeners through `WebRequestAPI`, which validates registrations
// before they reach the `WebRequestEventRouter`.
class WebRequestAPIListenerValidationTest
    : public WebRequestEventRouterContextDispatchTest {
 protected:
  static constexpr const char* kWebViewEventName =
      "webViewInternal.onBeforeSendHeaders";

  void SetUp() override {
    WebRequestEventRouterContextDispatchTest::SetUp();
    web_request_api_ = std::make_unique<WebRequestAPI>(browser_context());
  }

  void TearDown() override {
    web_request_api_->Shutdown();
    web_request_api_.reset();
    WebRequestEventRouterContextDispatchTest::TearDown();
  }

  // Simulates a renderer in `process()` registering a blocking listener for
  // `event_name` that claims to belong to the <webview> with instance ID 1.
  // `extension_id` is empty for non-extension (e.g. WebUI) embedders.
  void AddBlockingWebViewListener(const ExtensionId& extension_id,
                                  const std::string& event_name) {
    base::DictValue filter;
    filter.Set("urls", base::ListValue().Append("<all_urls>"));
    filter.Set("_options",
               base::DictValue()
                   .Set("extraInfo", base::ListValue().Append("blocking"))
                   .Set("webViewInstanceId", 1));
    web_request_api_->OnListenerAdded(EventListenerInfo(
        event_name, extension_id, /*listener_url=*/GURL(), &filter,
        browser_context(), process()->GetID(), kMainThreadId,
        blink::mojom::kInvalidServiceWorkerVersionId, /*is_lazy=*/false));
  }

  size_t CountListeners(const std::string& event_name) {
    return router()->GetListenerCountForTesting(browser_context(), event_name);
  }

 private:
  std::unique_ptr<WebRequestAPI> web_request_api_;
};

// Non-extension embedders (e.g. WebUI) skip the webview permission check, so a
// listener that claims a <webview> must be for a webview event. Otherwise, a
// renderer could register a blocking listener for all browser traffic without
// the webRequestBlocking permission. Regression test for crbug.com/496279876.
TEST_F(WebRequestAPIListenerValidationTest,
       RejectsWebViewListenerForNonWebViewEvent) {
  AddBlockingWebViewListener(/*extension_id=*/ExtensionId(), kEventName);
  EXPECT_EQ(0u, CountListeners(kEventName));

  // The same registration for the webview event is accepted.
  AddBlockingWebViewListener(/*extension_id=*/ExtensionId(), kWebViewEventName);
  EXPECT_EQ(1u, CountListeners(kWebViewEventName));

  // The rejection is not a renderer kill.
  EXPECT_EQ(0, process()->bad_msg_count());
}

// An extension without the webview permission can't register a listener that
// claims a <webview>.
TEST_F(WebRequestAPIListenerValidationTest,
       RejectsWebViewListenerWithoutWebViewPermission) {
  AddBlockingWebViewListener(extension_id(), kWebViewEventName);
  EXPECT_EQ(0u, CountListeners(kWebViewEventName));
  EXPECT_EQ(0, process()->bad_msg_count());
}

// Dispatch across a regular context and its off-the-record context, with the
// default spanning incognito mode: the extension has its listeners in the
// regular context, but observes and blocks requests from both.
// TODO(andreaorru): the level of simulation we need here in these unittests may
// be fragile. Rewrite these as browser tests with "real" extensions.
class WebRequestEventRouterContextDispatchIncognitoTest
    : public WebRequestEventRouterContextDispatchTest {
 protected:
  void SetUp() override {
    WebRequestEventRouterContextDispatchTest::SetUp();
    user_prefs::UserPrefs::Set(browser_context(), pref_service());
    user_prefs::UserPrefs::Set(incognito_context(), pref_service());
    incognito_event_router_ =
        CreateAndUseTestEventRouter<CapturingEventRouter>(incognito_context());
    ExtensionPrefs::Get(browser_context())
        ->SetIsIncognitoEnabled(extension_id(), true);
    WebRequestEventRouter::OnOTRBrowserContextCreated(browser_context(),
                                                      incognito_context());
  }

  void TearDown() override {
    incognito_event_router_ = nullptr;
    if (!otr_destroyed_) {
      DestroyOTRContext();
    }
    WebRequestEventRouterContextDispatchTest::TearDown();
  }

  // Simulates the destruction notification for the off-the-record context.
  void DestroyOTRContext() {
    WebRequestEventRouter::OnOTRBrowserContextDestroyed(browser_context(),
                                                        incognito_context());
    otr_destroyed_ = true;
  }

  // Starts the blocking "onBeforeSendHeaders" stage for `request` in the
  // incognito context. The completion callback stores its error code in
  // `incognito_result_`.
  int StartIncognitoOnBeforeSendHeaders(const WebRequestInfo* request) {
    return router()->OnBeforeSendHeaders(
        incognito_context(), request,
        base::BindLambdaForTesting(
            [this](const std::set<std::string>& removed_headers,
                   const std::set<std::string>& set_headers,
                   int error_code) { incognito_result_ = error_code; }),
        &incognito_headers_);
  }

  std::optional<int> incognito_result_;

 private:
  net::HttpRequestHeaders incognito_headers_;
  raw_ptr<CapturingEventRouter> incognito_event_router_ = nullptr;
  bool otr_destroyed_ = false;
};

// A blocked off-the-record request is resolved by the spanning extension's
// response and completion signal, which arrive with the regular context.
TEST_F(WebRequestEventRouterContextDispatchIncognitoTest,
       ResponseResolvesCrossContextTarget) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartIncognitoOnBeforeSendHeaders(request.get()));

  // The blocked request belongs to the off-the-record context.
  EXPECT_EQ(1u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));
  EXPECT_EQ(0u, router()->GetBlockedRequestCountForTesting(browser_context()));

  // The extension cancels the request; its response and completion signal
  // arrive with the regular context and must resolve the entry owned by the
  // off-the-record context.
  RespondWithCancel(request->id);
  EXPECT_FALSE(incognito_result_.has_value());
  FinishHandling(request->id);
  ASSERT_TRUE(incognito_result_.has_value());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, *incognito_result_);
  EXPECT_EQ(0u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));
}

// Removing the blocking listener does not resolve the pending target of an
// off-the-record request, since the target's context may still respond (e.g.
// a handler that removes its own listener and then returns a blocking
// response). The target is resolved by its completion signal, or by its
// teardown (see `WorkerStopResolvesCrossContextTarget`).
TEST_F(WebRequestEventRouterContextDispatchIncognitoTest,
       ListenerRemovalKeepsCrossContextTargetPending) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartIncognitoOnBeforeSendHeaders(request.get()));

  RemoveListener("http://example.com/*", ExtraInfoSpec::BLOCKING);
  EXPECT_EQ(0u, GetListenerCount());
  EXPECT_FALSE(incognito_result_.has_value());
  EXPECT_EQ(1u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));

  // The removed listener's response still applies.
  RespondWithCancel(request->id);
  FinishHandling(request->id);
  ASSERT_TRUE(incognito_result_.has_value());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, *incognito_result_);
  EXPECT_EQ(0u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));
}

// Each blocked request is owned by exactly the BrowserContext its request came
// from, even when requests from both contexts block on the same target.
TEST_F(WebRequestEventRouterContextDispatchIncognitoTest,
       BlockedRequestsAreIsolatedPerContext) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  // Block one request from each context on the same target.
  std::unique_ptr<WebRequestInfo> regular_request = CreateRequest(1);
  std::unique_ptr<WebRequestInfo> incognito_request = CreateRequest(2);
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartOnBeforeSendHeaders(regular_request.get()));
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartIncognitoOnBeforeSendHeaders(incognito_request.get()));

  // Each context owns exactly its own blocked request.
  EXPECT_EQ(1u, router()->GetBlockedRequestCountForTesting(browser_context()));
  EXPECT_EQ(1u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));

  // Resolving the regular request must not touch the incognito one.
  FinishHandling(regular_request->id);
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::OK, *result_);
  EXPECT_FALSE(incognito_result_.has_value());
  EXPECT_EQ(0u, router()->GetBlockedRequestCountForTesting(browser_context()));
  EXPECT_EQ(1u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));

  // Resolving the incognito request removes its entry.
  FinishHandling(incognito_request->id);
  ASSERT_TRUE(incognito_result_.has_value());
  EXPECT_EQ(net::OK, *incognito_result_);
  EXPECT_EQ(0u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));
}

// Shutdown of the off-the-record context must drop exactly its own blocked
// requests. A late completion signal for a dropped request is a no-op.
TEST_F(WebRequestEventRouterContextDispatchIncognitoTest,
       BlockedRequestClearedOnOTRShutdown) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  std::unique_ptr<WebRequestInfo> regular_request = CreateRequest(1);
  std::unique_ptr<WebRequestInfo> incognito_request = CreateRequest(2);
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartOnBeforeSendHeaders(regular_request.get()));
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartIncognitoOnBeforeSendHeaders(incognito_request.get()));

  // Destroying the off-the-record context drops its blocked request and only
  // that one.
  DestroyOTRContext();
  EXPECT_EQ(0u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));
  EXPECT_EQ(1u, router()->GetBlockedRequestCountForTesting(browser_context()));

  // A late completion signal for the dropped off-the-record request must not
  // run its callback.
  FinishHandling(incognito_request->id);
  EXPECT_FALSE(incognito_result_.has_value());

  // The regular context's blocked request is unaffected.
  EXPECT_FALSE(result_.has_value());
  FinishHandling(regular_request->id);
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::OK, *result_);
}

// In spanning-mode incognito, a regular-context target can block a request
// that the off-the-record context owns; the target's teardown must resolve
// that request.
TEST_F(WebRequestEventRouterContextDispatchIncognitoTest,
       WorkerStopResolvesCrossContextTarget) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING));

  std::unique_ptr<WebRequestInfo> request = CreateRequest(1);
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartIncognitoOnBeforeSendHeaders(request.get()));
  EXPECT_EQ(1u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));
  EXPECT_EQ(0u, router()->GetBlockedRequestCountForTesting(browser_context()));

  // The spanning extension's worker stops in the regular context.
  SimulateWorkerStopped();
  ASSERT_TRUE(incognito_result_.has_value());
  EXPECT_EQ(net::OK, *incognito_result_);
  EXPECT_EQ(0u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));
}

// Same as above, but with the extension in split incognito mode.
class WebRequestEventRouterContextDispatchSplitIncognitoTest
    : public WebRequestEventRouterContextDispatchIncognitoTest {
 protected:
  scoped_refptr<const Extension> BuildExtension() override {
    return ExtensionBuilder(kExtensionName)
        .AddHostPermission("<all_urls>")
        .SetManifestKey("incognito", "split")
        .Build();
  }

  // Registers a lazy blocking listener in the incognito context, as the
  // extension's incognito instance would.
  bool AddIncognitoLazyListener(const std::string& url_pattern) {
    WebRequestEventRouter::RequestFilter filter;
    filter.urls.AddPattern(
        URLPattern(kWebRequestFilterValidSchemes, url_pattern));
    return router()->AddEventListener(
        incognito_context(), extension_id(), kExtensionName, kEventName,
        std::move(filter), ExtraInfoSpec::BLOCKING, /*render_process_id=*/-1,
        /*web_view_instance_id=*/0, kMainThreadId,
        blink::mojom::kInvalidServiceWorkerVersionId, /*is_lazy=*/true);
  }
};

// In split-mode incognito, a worker stop must resolve only its own context's
// lazy targets; the other context's lazy targets for the same extension stay
// pending.
TEST_F(WebRequestEventRouterContextDispatchSplitIncognitoTest,
       WorkerStopKeepsOtherContextLazyTarget) {
  ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING,
                          /*is_lazy=*/true));
  ASSERT_TRUE(AddIncognitoLazyListener("http://example.com/*"));

  // Both listeners match both requests, but split-mode keeps each request on
  // its own context's listener.
  std::unique_ptr<WebRequestInfo> regular_request = CreateRequest(1);
  std::unique_ptr<WebRequestInfo> incognito_request = CreateRequest(2);
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartOnBeforeSendHeaders(regular_request.get()));
  ASSERT_EQ(net::ERR_IO_PENDING,
            StartIncognitoOnBeforeSendHeaders(incognito_request.get()));

  // The regular context's worker stops. Only the regular context's lazy
  // target resolves; the incognito one keeps blocking its request.
  SimulateWorkerStopped();
  ASSERT_TRUE(result_.has_value());
  EXPECT_EQ(net::OK, *result_);
  EXPECT_FALSE(incognito_result_.has_value());
  EXPECT_EQ(1u,
            router()->GetBlockedRequestCountForTesting(incognito_context()));

  router()->OnRequestWillBeDestroyed(incognito_context(),
                                     incognito_request.get());
}

// Verifies that under `kWebRequestProxyNavigationResponseTaskRunner`, cloned
// `URLLoaderFactory` and `TrustedHeaderClient` receivers bind to
// `navigation_response_task_runner_` rather than falling back to
// `SequencedTaskRunner::GetCurrentDefault()`, and that under
// `kWebRequestProxyMoveResponse`, `ContinueToResponseStarted()` moves
// `current_response_` while preserving `Set-Cookie` headers merged from
// `OnHeadersReceived()` and the `cache_storage_side_data_writer` Mojo pipe.
TEST_P(WebRequestEventRouterNavigationTaskRunnerTest,
       ProxyingURLLoaderFactoryNavigationTaskRunner) {
  declarative_net_request::RulesMonitorService::GetFactoryInstance()
      ->SetTestingFactoryAndUse(
          browser_context(),
          base::BindRepeating([](content::BrowserContext* context)
                                  -> std::unique_ptr<KeyedService> {
            return declarative_net_request::RulesMonitorService::
                CreateInstanceForTesting(context);
          }));
  ASSERT_TRUE(
      AddListener("http://example.com/*", ExtraInfoSpec::EXTRA_HEADERS));
  ASSERT_TRUE(AddListener(
      "http://example.com/*",
      ExtraInfoSpec::RESPONSE_HEADERS | ExtraInfoSpec::EXTRA_HEADERS,
      /*is_lazy=*/false,
      extension_web_request_api_constants::kOnResponseStartedEvent));

  auto nav_task_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  WebRequestAPI::RequestIDGenerator request_id_generator;
  WebRequestAPI::ProxySet proxies;
  network::URLLoaderFactoryBuilder factory_builder;
  mojo::Remote<network::mojom::TrustedURLLoaderHeaderClient>
      header_client_factory;

  WebRequestProxyingURLLoaderFactory::StartProxying(
      browser_context(), /*render_process_id=*/-1, /*frame_routing_id=*/0,
      /*view_routing_id=*/0, &request_id_generator,
      std::make_unique<ExtensionNavigationUIData>(),
      /*navigation_id=*/42, ukm::kInvalidSourceIdObj, factory_builder,
      header_client_factory.BindNewPipeAndPassReceiver(), &proxies,
      content::ContentBrowserClient::URLLoaderFactoryType::kNavigation,
      nav_task_runner);

  network::TestURLLoaderFactory terminal_factory;
  mojo::PendingRemote<network::mojom::URLLoaderFactory> terminal_remote;
  terminal_factory.Clone(terminal_remote.InitWithNewPipeAndPassReceiver());
  mojo::Remote<network::mojom::URLLoaderFactory> proxy_factory;
  std::move(factory_builder)
      .Finish(proxy_factory.BindNewPipeAndPassReceiver(),
              std::move(terminal_remote));

  mojo::Remote<network::mojom::URLLoaderFactory> cloned_factory;
  proxy_factory->Clone(cloned_factory.BindNewPipeAndPassReceiver());
  RunPendingTasksKeepingDefaultRunner(*nav_task_runner);

  network::ResourceRequest request;
  request.url = GURL("http://example.com/index.html");
  request.destination = network::mojom::RequestDestination::kDocument;
  request.is_outermost_main_frame = true;
  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  constexpr int32_t kRequestId = 7;
  cloned_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), kRequestId,
      network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_EQ(navigation_task_runner_enabled(),
            nav_task_runner->HasPendingTask());
  RunPendingTasksKeepingDefaultRunner(*nav_task_runner);
  terminal_factory.WaitForRequest(request.url);

  mojo::Remote<network::mojom::TrustedHeaderClient> header_client;
  header_client_factory->OnLoaderCreated(
      kRequestId, header_client.BindNewPipeAndPassReceiver());
  RunPendingTasksKeepingDefaultRunner(*nav_task_runner);

  base::test::TestFuture<int32_t, const std::optional<std::string>&,
                         const std::optional<GURL>&>
      headers_future;
  header_client->OnHeadersReceived(
      net::HttpUtil::AssembleRawHeaders(
          "HTTP/1.1 200 OK\r\nSet-Cookie: foo=bar\r\n\r\n"),
      net::IPEndPoint(), std::nullopt, headers_future.GetCallback());
  EXPECT_EQ(navigation_task_runner_enabled(),
            nav_task_runner->HasPendingTask());
  RunPendingTasksKeepingDefaultRunner(*nav_task_runner);
  EXPECT_EQ(net::OK, headers_future.Get<0>());

  auto response_head = network::CreateURLResponseHead(net::HTTP_OK);
  response_head->content_length = 1234;
  response_head->headers->AddHeader("X-Test-Header", "baz");
  mojo::PendingReceiver<network::mojom::CacheStorageSideDataWriter>
      side_data_writer_receiver = response_head->cache_storage_side_data_writer
                                      .InitWithNewPipeAndPassReceiver();
  EXPECT_TRUE(terminal_factory.SimulateResponseForPendingRequest(
      request.url, network::URLLoaderCompletionStatus(net::OK),
      std::move(response_head), ""));
  RunPendingTasksKeepingDefaultRunner(*nav_task_runner);
  client.RunUntilComplete();
  // `HttpResponseHeaders::SerializeForMojoIpc()` (`PERSIST_SANS_COOKIES`)
  // strips `Set-Cookie` when `target_client_->OnReceiveResponse()` serializes
  // `URLResponseHead` over Mojo to `client`, so verify the merged `Set-Cookie`
  // header on the `onResponseStarted` event dispatched from
  // `ContinueToResponseStarted()`, and verify non-cookie headers and
  // `cache_storage_side_data_writer` on `client.response_head()`.
  EXPECT_TRUE(
      HasResponseStartedHeader(dispatched_events(), "Set-Cookie", "foo=bar"));
  ASSERT_TRUE(client.response_head());
  EXPECT_EQ(1234, client.response_head()->content_length);
  ASSERT_TRUE(client.response_head()->headers);
  EXPECT_TRUE(
      client.response_head()->headers->HasHeaderValue("X-Test-Header", "baz"));
  EXPECT_TRUE(
      client.response_head()->cache_storage_side_data_writer.is_valid());
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebRequestEventRouterNavigationTaskRunnerTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

class WebRequestEventRouterSubresourceTaskRunnerTest
    : private WithNavigationResponseTaskRunnerFeature,
      public WebRequestEventRouterContextDispatchTest {
 public:
  WebRequestEventRouterSubresourceTaskRunnerTest()
      : WithNavigationResponseTaskRunnerFeature(false) {}
};

// Verifies that for `kDocumentSubResource` factories, passing a non-null task
// runner binds cloned `URLLoaderFactory` receivers and `TrustedHeaderClient`
// receivers to that task runner unconditionally (even when
// `kWebRequestProxyNavigationResponseTaskRunner` is disabled).
TEST_F(WebRequestEventRouterSubresourceTaskRunnerTest,
       DocumentSubResourceBindsSecondaryReceiversToTaskRunner) {
  ASSERT_FALSE(base::FeatureList::IsEnabled(
      extensions_features::kWebRequestProxyNavigationResponseTaskRunner));
  declarative_net_request::RulesMonitorService::GetFactoryInstance()
      ->SetTestingFactoryAndUse(
          browser_context(),
          base::BindRepeating([](content::BrowserContext* context)
                                  -> std::unique_ptr<KeyedService> {
            return declarative_net_request::RulesMonitorService::
                CreateInstanceForTesting(context);
          }));
  ASSERT_TRUE(
      AddListener("http://example.com/*", ExtraInfoSpec::EXTRA_HEADERS));
  ASSERT_TRUE(AddListener(
      "http://example.com/*",
      ExtraInfoSpec::RESPONSE_HEADERS | ExtraInfoSpec::EXTRA_HEADERS,
      /*is_lazy=*/false,
      extension_web_request_api_constants::kOnResponseStartedEvent));

  auto subresource_task_runner =
      base::MakeRefCounted<base::TestSimpleTaskRunner>();
  WebRequestAPI::RequestIDGenerator request_id_generator;
  WebRequestAPI::ProxySet proxies;
  network::URLLoaderFactoryBuilder factory_builder;
  mojo::Remote<network::mojom::TrustedURLLoaderHeaderClient>
      header_client_factory;

  WebRequestProxyingURLLoaderFactory::StartProxying(
      browser_context(), /*render_process_id=*/1, /*frame_routing_id=*/0,
      /*view_routing_id=*/0, &request_id_generator,
      /*navigation_ui_data=*/nullptr, /*navigation_id=*/std::nullopt,
      ukm::kInvalidSourceIdObj, factory_builder,
      header_client_factory.BindNewPipeAndPassReceiver(), &proxies,
      content::ContentBrowserClient::URLLoaderFactoryType::kDocumentSubResource,
      subresource_task_runner);

  network::TestURLLoaderFactory terminal_factory;
  mojo::PendingRemote<network::mojom::URLLoaderFactory> terminal_remote;
  terminal_factory.Clone(terminal_remote.InitWithNewPipeAndPassReceiver());
  mojo::Remote<network::mojom::URLLoaderFactory> proxy_factory;
  std::move(factory_builder)
      .Finish(proxy_factory.BindNewPipeAndPassReceiver(),
              std::move(terminal_remote));

  mojo::Remote<network::mojom::URLLoaderFactory> cloned_factory;
  proxy_factory->Clone(cloned_factory.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(subresource_task_runner->HasPendingTask());
  RunPendingTasksKeepingDefaultRunner(*subresource_task_runner);

  network::ResourceRequest request;
  request.url = GURL("http://example.com/subresource.js");
  request.destination = network::mojom::RequestDestination::kScript;
  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  constexpr int32_t kRendererRequestId = 11;
  cloned_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), kRendererRequestId,
      network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_TRUE(subresource_task_runner->HasPendingTask());
  RunPendingTasksKeepingDefaultRunner(*subresource_task_runner);
  terminal_factory.WaitForRequest(request.url);
  ASSERT_EQ(1, terminal_factory.NumPending());
  const int32_t network_service_request_id =
      terminal_factory.GetPendingRequest(0)->request_id;

  mojo::Remote<network::mojom::TrustedHeaderClient> header_client;
  header_client_factory->OnLoaderCreated(
      network_service_request_id, header_client.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(subresource_task_runner->HasPendingTask());
  RunPendingTasksKeepingDefaultRunner(*subresource_task_runner);

  base::test::TestFuture<int32_t, const std::optional<net::HttpRequestHeaders>&,
                         std::optional<base::DictValue>>
      before_send_future;
  header_client->OnBeforeSendHeaders(request.url, net::HttpRequestHeaders(),
                                     before_send_future.GetCallback());
  EXPECT_TRUE(subresource_task_runner->HasPendingTask());
  RunPendingTasksKeepingDefaultRunner(*subresource_task_runner);
  EXPECT_EQ(net::OK, before_send_future.Get<0>());

  base::test::TestFuture<int32_t, const std::optional<std::string>&,
                         const std::optional<GURL>&>
      headers_future;
  header_client->OnHeadersReceived(
      net::HttpUtil::AssembleRawHeaders(
          "HTTP/1.1 200 OK\r\nSet-Cookie: sub=1\r\n\r\n"),
      net::IPEndPoint(), std::nullopt, headers_future.GetCallback());
  EXPECT_TRUE(subresource_task_runner->HasPendingTask());
  RunPendingTasksKeepingDefaultRunner(*subresource_task_runner);
  EXPECT_EQ(net::OK, headers_future.Get<0>());

  auto response_head = network::CreateURLResponseHead(net::HTTP_OK);
  EXPECT_TRUE(terminal_factory.SimulateResponseForPendingRequest(
      request.url, network::URLLoaderCompletionStatus(net::OK),
      std::move(response_head), ""));
  RunPendingTasksKeepingDefaultRunner(*subresource_task_runner);
  client.RunUntilComplete();
  EXPECT_TRUE(
      HasResponseStartedHeader(dispatched_events(), "Set-Cookie", "sub=1"));
}

class WebRequestProxyingURLLoaderFactoryDisconnectTest
    : public WebRequestEventRouterContextDispatchTest {
 protected:
  static constexpr const char* kOnBeforeRequest =
      api::web_request::OnBeforeRequest::kEventName;
  static constexpr const char* kOnErrorOccurred =
      api::web_request::OnErrorOccurred::kEventName;
  static constexpr const char* kOnAuthRequired =
      extension_web_request_api_constants::kOnAuthRequiredEvent;

  struct ProxiedFactory {
    mojo::Remote<network::mojom::TrustedURLLoaderHeaderClient> header_client;
    network::TestURLLoaderFactory terminal;
    mojo::Remote<network::mojom::URLLoaderFactory> proxy;
  };

  void SetUp() override {
    WebRequestEventRouterContextDispatchTest::SetUp();
    declarative_net_request::RulesMonitorService::GetFactoryInstance()
        ->SetTestingFactoryAndUse(
            browser_context(),
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return declarative_net_request::RulesMonitorService::
                  CreateInstanceForTesting(context);
            }));
    ASSERT_TRUE(AddListener("http://example.com/*", ExtraInfoSpec::BLOCKING,
                            /*is_lazy=*/false, kOnBeforeRequest));
    ASSERT_TRUE(AddListener("http://example.com/*", /*extra_info_spec=*/0,
                            /*is_lazy=*/false, kOnErrorOccurred));
    ASSERT_TRUE(AddListener("http://example.com/*",
                            ExtraInfoSpec::ASYNC_BLOCKING, /*is_lazy=*/false,
                            kOnAuthRequired));
    factory_ = CreateProxy(process_id());
  }

  std::unique_ptr<ProxiedFactory> CreateProxy(int render_process_id) {
    auto created = std::make_unique<ProxiedFactory>();
    network::URLLoaderFactoryBuilder factory_builder;
    WebRequestProxyingURLLoaderFactory::StartProxying(
        browser_context(), render_process_id, /*frame_routing_id=*/1,
        /*view_routing_id=*/1, &request_id_generator_,
        /*navigation_ui_data=*/nullptr, /*navigation_id=*/std::nullopt,
        ukm::kInvalidSourceIdObj, factory_builder,
        created->header_client.BindNewPipeAndPassReceiver(), &proxies_,
        content::ContentBrowserClient::URLLoaderFactoryType::
            kDocumentSubResource,
        /*navigation_response_task_runner=*/nullptr);
    mojo::PendingRemote<network::mojom::URLLoaderFactory> terminal_remote;
    created->terminal.Clone(terminal_remote.InitWithNewPipeAndPassReceiver());
    std::move(factory_builder)
        .Finish(created->proxy.BindNewPipeAndPassReceiver(),
                std::move(terminal_remote));
    return created;
  }

  std::optional<uint64_t> StartRequest(
      ProxiedFactory& factory,
      int32_t client_request_id,
      const GURL& url,
      mojo::Remote<network::mojom::URLLoader>& loader,
      network::TestURLLoaderClient& client) {
    network::ResourceRequest request;
    request.url = url;
    factory.proxy->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), client_request_id,
        network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    factory.proxy.FlushForTesting();
    return FindDispatchedEventRequestId(dispatched_events(), kOnBeforeRequest,
                                        url);
  }

  void SimulateRedirect(ProxiedFactory& factory,
                        const GURL& initial_url,
                        const GURL& target_url,
                        network::TestURLLoaderClient& client) {
    factory.terminal.WaitForRequest(initial_url);
    ASSERT_EQ(1, factory.terminal.NumPending());
    net::RedirectInfo redirect_info;
    redirect_info.status_code = net::HTTP_FOUND;
    redirect_info.new_method = "GET";
    redirect_info.new_url = target_url;
    auto redirect_head = network::CreateURLResponseHead(net::HTTP_FOUND);
    redirect_head->headers->AddHeader("Location", target_url.spec());
    factory.terminal.GetPendingRequest(0)->client->OnReceiveRedirect(
        redirect_info, std::move(redirect_head));
    client.RunUntilRedirectReceived();
    ASSERT_TRUE(client.has_received_redirect());
  }

  std::optional<uint64_t> StartRedirectAndFollowDisconnect(
      ProxiedFactory& factory,
      int32_t client_request_id,
      const GURL& initial_url,
      const GURL& target_url) {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    std::optional<uint64_t> id =
        StartRequest(factory, client_request_id, initial_url, loader, client);
    if (!id.has_value()) {
      return std::nullopt;
    }
    FinishHandling(*id, kOnBeforeRequest);
    SimulateRedirect(factory, initial_url, target_url, client);
    loader.ResetWithReason(network::mojom::URLLoader::kClientDisconnectReason,
                           blink::ThrottlingURLLoader::kFollowRedirectReason);
    client.RunUntilDisconnect();
    EXPECT_FALSE(client.has_received_completion());
    factory.terminal.pending_requests()->clear();
    return id;
  }

  void ExpectAuthRequestFailsClosed(int32_t network_service_request_id,
                                    const GURL& request_url) {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&, bool>
        auth_future;
    auto auth_headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders(
            "HTTP/1.1 407 Proxy Authentication Required\r\n\r\n"));
    proxies_.MaybeProxyAuthRequest(
        net::AuthChallengeInfo(), auth_headers,
        content::GlobalRequestID(
            content::ToOriginatingProcessIdUnsafe(process_id()),
            network_service_request_id),
        auth_future.GetCallback());
    EXPECT_EQ(std::nullopt, auth_future.Get<0>());
    EXPECT_TRUE(auth_future.Get<1>());
    EXPECT_FALSE(FindDispatchedEventRequestId(dispatched_events(),
                                              kOnAuthRequired, request_url)
                     .has_value());
  }

  WebRequestAPI::RequestIDGenerator request_id_generator_;
  WebRequestAPI::ProxySet proxies_;
  std::unique_ptr<ProxiedFactory> factory_;
};

// Disconnecting with `kFollowRedirectReason` when no redirect is pending aborts
// without saving the ID; a delayed response for the first request must not
// unblock the second.
TEST_F(WebRequestProxyingURLLoaderFactoryDisconnectTest,
       UnexpectedFollowRedirectDisconnectDoesNotSaveId) {
  constexpr int32_t kClientId = 7;
  const GURL first_url("http://example.com/first");
  const GURL second_url("http://example.com/second");

  mojo::Remote<network::mojom::URLLoader> loader1;
  network::TestURLLoaderClient client1;
  std::optional<uint64_t> first_id =
      StartRequest(*factory_, kClientId, first_url, loader1, client1);
  ASSERT_TRUE(first_id.has_value());

  loader1.ResetWithReason(network::mojom::URLLoader::kClientDisconnectReason,
                          blink::ThrottlingURLLoader::kFollowRedirectReason);
  client1.RunUntilDisconnect();
  ASSERT_TRUE(client1.has_received_completion());
  EXPECT_EQ(net::ERR_ABORTED, client1.completion_status().error_code);
  EXPECT_EQ(first_id, FindDispatchedEventRequestId(
                          dispatched_events(), kOnErrorOccurred, first_url));

  mojo::Remote<network::mojom::URLLoader> loader2;
  network::TestURLLoaderClient client2;
  std::optional<uint64_t> second_id =
      StartRequest(*factory_, kClientId, second_url, loader2, client2);
  ASSERT_TRUE(second_id.has_value());
  EXPECT_NE(*first_id, *second_id);

  FinishHandling(*first_id, kOnBeforeRequest);
  EXPECT_EQ(1u, router()->GetBlockedRequestCountForTesting(browser_context()));
  EXPECT_EQ(0, factory_->terminal.NumPending());

  RespondWithCancel(*second_id, kOnBeforeRequest);
  FinishHandling(*second_id, kOnBeforeRequest);
  client2.RunUntilComplete();
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, client2.completion_status().error_code);
}

// Disconnecting without `kFollowRedirectReason`, disconnecting after
// `FollowRedirect()` cleared `deferred_redirect_url_`, or disconnecting when
// `deferred_redirect_url_` is an invalid GURL all abort with `ERR_ABORTED`
// without saving the ID.
TEST_F(WebRequestProxyingURLLoaderFactoryDisconnectTest,
       PlainPostFollowAndInvalidRedirectDisconnectsDoNotSaveId) {
  enum class Mode { kPlainDisconnect, kPostFollow, kInvalidRedirectUrl };
  int32_t client_id = 8;
  for (Mode mode :
       {Mode::kPlainDisconnect, Mode::kPostFollow, Mode::kInvalidRedirectUrl}) {
    ++client_id;
    const GURL redirect_url("http://example.com/r_" +
                            base::NumberToString(client_id));
    const GURL target_url =
        (mode == Mode::kInvalidRedirectUrl)
            ? GURL()
            : GURL("http://example.com/t_" + base::NumberToString(client_id));
    const GURL next_url("http://example.com/n_" +
                        base::NumberToString(client_id));

    mojo::Remote<network::mojom::URLLoader> loader1;
    network::TestURLLoaderClient client1;
    std::optional<uint64_t> id1 =
        StartRequest(*factory_, client_id, redirect_url, loader1, client1);
    ASSERT_TRUE(id1.has_value());
    FinishHandling(*id1, kOnBeforeRequest);
    SimulateRedirect(*factory_, redirect_url, target_url, client1);

    if (mode == Mode::kPostFollow) {
      loader1->FollowRedirect(network::HttpRequestHeadersUpdateParams(),
                              std::nullopt);
      loader1.FlushForTesting();
    }
    if (mode == Mode::kPlainDisconnect) {
      loader1.reset();
    } else {
      loader1.ResetWithReason(
          network::mojom::URLLoader::kClientDisconnectReason,
          blink::ThrottlingURLLoader::kFollowRedirectReason);
    }
    client1.RunUntilDisconnect();
    ASSERT_TRUE(client1.has_received_completion());
    EXPECT_EQ(net::ERR_ABORTED, client1.completion_status().error_code);
    const GURL& expected_error_url =
        (mode == Mode::kPostFollow) ? target_url : redirect_url;
    EXPECT_EQ(
        id1, FindDispatchedEventRequestId(dispatched_events(), kOnErrorOccurred,
                                          expected_error_url));
    factory_->terminal.pending_requests()->clear();

    mojo::Remote<network::mojom::URLLoader> loader2;
    network::TestURLLoaderClient client2;
    std::optional<uint64_t> id2 = StartRequest(
        *factory_, client_id, target_url.is_valid() ? target_url : next_url,
        loader2, client2);
    ASSERT_TRUE(id2.has_value());
    EXPECT_NE(*id1, *id2);
  }
}

// Verifies proxy-to-RequestIDGenerator wiring on a valid
// `kFollowRedirectReason` disconnect: another process cannot reclaim or clear
// the saved ID, a matching process+URL reclaims it, and a mismatched URL
// allocates a fresh ID.
TEST_F(WebRequestProxyingURLLoaderFactoryDisconnectTest,
       ValidRedirectDisconnectScopesSavedIdByProcessAndUrl) {
  constexpr int32_t kClientId = 20;
  const GURL target_url("http://example.com/target");
  std::optional<uint64_t> redirect_id = StartRedirectAndFollowDisconnect(
      *factory_, kClientId, GURL("http://example.com/redirect"), target_url);
  ASSERT_TRUE(redirect_id.has_value());

  // Different renderer process cannot reclaim or clear the saved ID.
  std::unique_ptr<ProxiedFactory> other_factory = CreateProxy(process_id() + 1);
  mojo::Remote<network::mojom::URLLoader> other_loader;
  network::TestURLLoaderClient other_client;
  std::optional<uint64_t> other_id = StartRequest(
      *other_factory, kClientId, target_url, other_loader, other_client);
  ASSERT_TRUE(other_id.has_value());
  EXPECT_NE(*redirect_id, *other_id);

  // Original process targeting the announced redirect URL reclaims it.
  mojo::Remote<network::mojom::URLLoader> loader2;
  network::TestURLLoaderClient client2;
  std::optional<uint64_t> reclaimed_id =
      StartRequest(*factory_, kClientId, target_url, loader2, client2);
  ASSERT_TRUE(reclaimed_id.has_value());
  EXPECT_EQ(*redirect_id, *reclaimed_id);

  // Mismatched URL on a subsequent valid redirect disconnect gets a fresh ID.
  constexpr int32_t kMismatchClientId = 21;
  const GURL expected_url("http://example.com/expected_target");
  const GURL wrong_url("http://example.com/wrong_target");
  std::optional<uint64_t> mismatch_redirect_id =
      StartRedirectAndFollowDisconnect(
          *factory_, kMismatchClientId,
          GURL("http://example.com/redirect_mismatch"), expected_url);
  ASSERT_TRUE(mismatch_redirect_id.has_value());

  mojo::Remote<network::mojom::URLLoader> loader3;
  network::TestURLLoaderClient client3;
  std::optional<uint64_t> mismatched_id =
      StartRequest(*factory_, kMismatchClientId, wrong_url, loader3, client3);
  ASSERT_TRUE(mismatched_id.has_value());
  EXPECT_NE(*mismatch_redirect_id, *mismatched_id);
}

// Verifies that `HandleAuthRequest()` fails closed without dispatching
// `onAuthRequired` for both branches of its guard: when `target_loader_` is
// unbound (`deferred_redirect_url_` unset) and when `deferred_redirect_url_` is
// pending (`target_loader_` bound).
TEST_F(WebRequestProxyingURLLoaderFactoryDisconnectTest,
       HandleAuthRequestFailsClosedWhenLoaderUnboundOrRedirectPending) {
  constexpr int32_t kClientId = 30;
  const GURL redirect_url("http://example.com/auth_race_redirect");
  const GURL target_url("http://example.com/auth_race_target");

  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  std::optional<uint64_t> redirect_id =
      StartRequest(*factory_, kClientId, redirect_url, loader, client);
  ASSERT_TRUE(redirect_id.has_value());

  // 1. Blocked in `onBeforeRequest`: `deferred_redirect_url_` is unset and
  // `target_loader_` is not yet bound. The first child-process request on a
  // fresh `RequestIDGenerator` receives network request ID 1.
  ASSERT_EQ(0, factory_->terminal.NumPending());
  constexpr int32_t kFirstNetworkRequestId = 1;
  ExpectAuthRequestFailsClosed(kFirstNetworkRequestId, redirect_url);

  // Unblock `onBeforeRequest` and verify the network service sees the exact
  // same request ID, then deliver a redirect so `deferred_redirect_url_` is set
  // while `target_loader_` remains bound.
  FinishHandling(*redirect_id, kOnBeforeRequest);
  factory_->terminal.WaitForRequest(redirect_url);
  ASSERT_EQ(1, factory_->terminal.NumPending());
  ASSERT_EQ(kFirstNetworkRequestId,
            factory_->terminal.GetPendingRequest(0)->request_id);
  SimulateRedirect(*factory_, redirect_url, target_url, client);

  // 2. Pending redirect (`deferred_redirect_url_` set, `target_loader_` bound).
  ExpectAuthRequestFailsClosed(kFirstNetworkRequestId, redirect_url);

  loader.reset();
  client.RunUntilDisconnect();
  factory_->terminal.pending_requests()->clear();
}

}  // namespace extensions
