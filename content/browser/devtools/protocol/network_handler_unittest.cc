// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/network_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "content/browser/devtools/devtools_agent_host_impl.h"
#include "content/browser/devtools/protocol/runtime.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/test_render_view_host.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/blocked_by_response_reason.mojom.h"
#include "services/network/public/mojom/cors.mojom.h"
#include "services/network/public/mojom/http_raw_headers.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/referrer_policy.mojom.h"
#include "services/network/test/test_network_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom.h"
#include "third_party/blink/public/mojom/loader/mixed_content.mojom-shared.h"
#include "third_party/blink/public/platform/resource_request_blocked_reason.h"
#include "url/gurl.h"

namespace content::protocol {
namespace {

constexpr std::string_view kThrottlingRule =
    R"({"matchedNetworkConditions": [{"urlPattern": "", "latency": 100,
        "downloadThroughput": -1, "uploadThroughput": -1}]})";

// Counts the network conditions that a network context is told to apply.
class ConditionsRecordingNetworkContext : public network::TestNetworkContext {
 public:
  mojo::PendingRemote<network::mojom::NetworkContext>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Flush() { receiver_.FlushForTesting(); }

  int set_conditions_calls() const { return set_conditions_calls_; }
  int set_socket_layer_conditions_calls() const {
    return set_socket_layer_conditions_calls_;
  }
  int clear_socket_layer_conditions_calls() const {
    return clear_socket_layer_conditions_calls_;
  }

  // network::mojom::NetworkContext:
  void SetNetworkConditions(
      const base::UnguessableToken& throttling_profile_id,
      const base::UnguessableToken& throttling_client_id,
      std::vector<network::mojom::MatchedNetworkConditionsPtr> conditions,
      bool block_p2p) override {
    ++set_conditions_calls_;
  }
  void SetSocketLayerNetworkConditions(
      const base::UnguessableToken& throttling_profile_id,
      const base::UnguessableToken& throttling_client_id,
      uint64_t client_order,
      base::TimeDelta latency,
      double download_throughput_bytes_per_second,
      double upload_throughput_bytes_per_second) override {
    ++set_socket_layer_conditions_calls_;
  }
  void ClearSocketLayerNetworkConditions(
      const base::UnguessableToken& throttling_profile_id,
      const base::UnguessableToken& throttling_client_id) override {
    ++clear_socket_layer_conditions_calls_;
  }

 private:
  mojo::Receiver<network::mojom::NetworkContext> receiver_{this};
  int set_conditions_calls_ = 0;
  int set_socket_layer_conditions_calls_ = 0;
  int clear_socket_layer_conditions_calls_ = 0;
};

// A storage partition, in a browser context of its own, whose network context
// records the network conditions it's told to apply.
class RecordingStoragePartition {
 public:
  RecordingStoragePartition()
      : browser_context_(std::make_unique<TestBrowserContext>()) {
    partition()->SetNetworkContextForTesting(
        network_context_.BindNewPipeAndPassRemote());
  }

  StoragePartitionImpl* partition() {
    return static_cast<StoragePartitionImpl*>(
        browser_context_->GetDefaultStoragePartition());
  }

  ConditionsRecordingNetworkContext& network_context() {
    network_context_.Flush();
    return network_context_;
  }

  // Destroys the partition, by destroying its browser context.
  void Destroy() { browser_context_.reset(); }

 private:
  ConditionsRecordingNetworkContext network_context_;
  std::unique_ptr<TestBrowserContext> browser_context_;
};

class TestDevToolsClient : public DevToolsAgentHostClient {
 public:
  const std::vector<std::string>& messages() const { return messages_; }

  // DevToolsAgentHostClient:
  void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    messages_.emplace_back(base::as_string_view(message));
  }
  void AgentHostClosed(DevToolsAgentHost* agent_host) override {}

 private:
  std::vector<std::string> messages_;
};

// Tests that a NetworkHandler copes with its storage partition being destroyed
// first. That happens when the handler of an installing service worker gets the
// worker's storage partition from ThrottleServiceWorkerMainScriptFetch(), which
// the tests simulate with SetStoragePartition(), and the worker's browser
// context is disposed of before the worker starts: the worker's DevTools host,
// and so the handler, outlive the partition.
class NetworkHandlerStoragePartitionTest
    : public RenderViewHostImplTestHarness {
 protected:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    agent_host_ = DevToolsAgentHost::GetOrCreateFor(web_contents());
    ASSERT_TRUE(agent_host_->AttachClient(&client_));
    std::vector<NetworkHandler*> handlers = NetworkHandler::ForAgentHost(
        static_cast<DevToolsAgentHostImpl*>(agent_host_.get()));
    ASSERT_EQ(handlers.size(), 1u);
    handler_ = handlers.front();
  }

  void TearDown() override {
    if (handler_) {
      Detach();
    }
    agent_host_ = nullptr;
    RenderViewHostImplTestHarness::TearDown();
  }

  NetworkHandler& handler() { return *handler_; }

  // Sends a command, and returns whether it succeeded.
  bool SendCommand(std::string_view method, std::string_view params = "{}") {
    const int id = ++last_command_id_;
    const std::string command = base::StrCat(
        {R"({"id": )", base::NumberToString(id), R"(, "method": ")", method,
         R"(", "params": )", params, "}"});
    agent_host_->DispatchProtocolMessage(&client_, base::as_byte_span(command));
    for (const std::string& message : client_.messages()) {
      std::optional<base::DictValue> response =
          base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
      if (response && response->FindInt("id") == id) {
        return !response->FindDict("error");
      }
    }
    ADD_FAILURE() << "No response to " << method;
    return false;
  }

  // Detaches the session, which disables its handlers.
  void Detach() {
    handler_ = nullptr;
    EXPECT_TRUE(agent_host_->DetachClient(&client_));
  }

 private:
  scoped_refptr<DevToolsAgentHost> agent_host_;
  TestDevToolsClient client_;
  raw_ptr<NetworkHandler> handler_ = nullptr;
  int last_command_id_ = 0;
};

TEST_F(NetworkHandlerStoragePartitionTest, OutlivesStoragePartition) {
  RecordingStoragePartition storage_partition;
  handler().SetStoragePartition(storage_partition.partition());
  ASSERT_TRUE(
      SendCommand("Network.emulateNetworkConditionsByRule", kThrottlingRule));
  EXPECT_EQ(storage_partition.network_context().set_conditions_calls(), 1);

  storage_partition.Destroy();

  // Commands that need the partition fail rather than use it, and so does
  // clearing the conditions when the session detaches.
  EXPECT_FALSE(SendCommand("Network.getCookies"));
  Detach();
}

TEST_F(NetworkHandlerStoragePartitionTest,
       OutlivesStoragePartitionWithSocketLayerThrottling) {
  base::test::ScopedFeatureList feature_list(
      network::features::kSocketLayerNetworkThrottling);
  RecordingStoragePartition storage_partition;
  handler().SetStoragePartition(storage_partition.partition());
  ASSERT_TRUE(
      SendCommand("Network.emulateNetworkConditionsByRule", kThrottlingRule));
  ConditionsRecordingNetworkContext& network_context =
      storage_partition.network_context();
  EXPECT_EQ(network_context.set_socket_layer_conditions_calls(), 1);
  // Offline emulation still applies at the request level.
  EXPECT_EQ(network_context.set_conditions_calls(), 1);

  storage_partition.Destroy();

  // Detaching clears the socket-layer conditions from where they were applied,
  // which went away with the partition.
  Detach();
}

// Socket-layer conditions move with the handler to another storage partition,
// and are cleared from the one they leave, and from the one they're in when the
// session detaches.
TEST_F(NetworkHandlerStoragePartitionTest,
       SocketLayerConditionsMoveToAnotherStoragePartition) {
  base::test::ScopedFeatureList feature_list(
      network::features::kSocketLayerNetworkThrottling);
  RecordingStoragePartition first_partition;
  RecordingStoragePartition second_partition;
  handler().SetStoragePartition(first_partition.partition());
  ASSERT_TRUE(
      SendCommand("Network.emulateNetworkConditionsByRule", kThrottlingRule));
  EXPECT_EQ(
      first_partition.network_context().set_socket_layer_conditions_calls(), 1);

  handler().SetStoragePartition(second_partition.partition());
  EXPECT_EQ(
      first_partition.network_context().clear_socket_layer_conditions_calls(),
      1);
  EXPECT_EQ(
      second_partition.network_context().set_socket_layer_conditions_calls(),
      1);

  Detach();
  EXPECT_EQ(
      second_partition.network_context().clear_socket_layer_conditions_calls(),
      1);
}

// When the storage partition that socket-layer conditions apply to is
// destroyed, they still move with the handler to another one.
TEST_F(NetworkHandlerStoragePartitionTest,
       SocketLayerConditionsMoveFromDestroyedStoragePartition) {
  base::test::ScopedFeatureList feature_list(
      network::features::kSocketLayerNetworkThrottling);
  RecordingStoragePartition first_partition;
  RecordingStoragePartition second_partition;
  handler().SetStoragePartition(first_partition.partition());
  ASSERT_TRUE(
      SendCommand("Network.emulateNetworkConditionsByRule", kThrottlingRule));
  EXPECT_EQ(
      first_partition.network_context().set_socket_layer_conditions_calls(), 1);

  first_partition.Destroy();
  handler().SetStoragePartition(second_partition.partition());
  EXPECT_EQ(
      second_partition.network_context().set_socket_layer_conditions_calls(),
      1);

  Detach();
  EXPECT_EQ(
      second_partition.network_context().clear_socket_layer_conditions_calls(),
      1);
}

// ---- Network events from typed renderer reports ----

// The loader id and the frame id of the reports of these tests.
base::UnguessableToken LoaderToken() {
  return base::UnguessableToken::CreateForTesting(1, 2);
}

base::UnguessableToken FrameToken() {
  return base::UnguessableToken::CreateForTesting(3, 4);
}

// Returns the CBOR of a CDP Runtime.StackTrace with one call frame of the
// function `function_name`.
std::vector<uint8_t> MakeStackTraceCbor(const std::string& function_name) {
  auto call_frames = std::make_unique<protocol::Array<Runtime::CallFrame>>();
  call_frames->push_back(Runtime::CallFrame::Create()
                             .SetFunctionName(function_name)
                             .SetScriptId("1")
                             .SetUrl("https://a.test/script.js")
                             .SetLineNumber(1)
                             .SetColumnNumber(2)
                             .Build());
  return Runtime::StackTrace::Create()
      .SetCallFrames(std::move(call_frames))
      .Build()
      ->Serialize();
}

blink::mojom::DevToolsNetworkEventPtr MakeRequestWillBeSent(
    const std::string& request_id,
    const std::string& url,
    blink::mojom::DevToolsRendererResponsePtr redirect_response = nullptr) {
  auto report = blink::mojom::DevToolsRendererRequestWillBeSent::New();
  report->request_id = request_id;
  report->loader_id = LoaderToken();
  report->frame_id = FrameToken();
  report->document_url = GURL("https://a.test/document");
  report->resource_type = blink::mojom::DevToolsRendererResourceType::kFetch;
  report->initiator = blink::mojom::DevToolsRendererInitiator::New();
  report->initiator->type = blink::mojom::DevToolsRendererInitiatorType::kOther;
  report->request = blink::mojom::DevToolsRendererRequest::New();
  report->request->url = GURL(url);
  report->request->method = "GET";
  report->request->priority = net::MEDIUM;
  report->redirect_response = std::move(redirect_response);
  report->timestamp = base::TimeTicks() + base::Seconds(2);
  report->wall_time = base::Time::FromSecondsSinceUnixEpoch(1000);
  return blink::mojom::DevToolsNetworkEvent::NewRequestWillBeSent(
      std::move(report));
}

blink::mojom::DevToolsNetworkEventPtr MakeDataReceived(
    const std::string& request_id) {
  auto report = blink::mojom::DevToolsRendererDataReceived::New();
  report->request_id = request_id;
  report->data_length = 10;
  report->encoded_data_length = 7;
  report->timestamp = base::TimeTicks() + base::Seconds(4);
  return blink::mojom::DevToolsNetworkEvent::NewDataReceived(std::move(report));
}

blink::mojom::DevToolsNetworkEventPtr MakeLoadingFinished(
    const std::string& request_id) {
  auto report = blink::mojom::DevToolsRendererLoadingFinished::New();
  report->request_id = request_id;
  report->encoded_data_length = 130;
  report->encoded_body_length = 7;
  report->timestamp = base::TimeTicks() + base::Seconds(5);
  return blink::mojom::DevToolsNetworkEvent::NewLoadingFinished(
      std::move(report));
}

blink::mojom::DevToolsRendererLoadingFailedPtr MakeLoadingFailedReport(
    const std::string& request_id,
    int error_code) {
  auto report = blink::mojom::DevToolsRendererLoadingFailed::New();
  report->request_id = request_id;
  report->resource_type = blink::mojom::DevToolsRendererResourceType::kFetch;
  report->error_code = error_code;
  report->timestamp = base::TimeTicks() + base::Seconds(5);
  return report;
}

// A harness with an enabled NetworkHandler of a frame target.
// kDevToolsNetworkEventsInBrowser is enabled.
class NetworkHandlerRendererReportTest : public RenderViewHostImplTestHarness {
 protected:
  NetworkHandlerRendererReportTest() {
    feature_list_.InitAndEnableFeature(
        network::features::kDevToolsNetworkEventsInBrowser);
  }

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    agent_host_ = DevToolsAgentHost::GetOrCreateFor(web_contents());
    ASSERT_TRUE(agent_host_->AttachClient(&client_));
    std::vector<NetworkHandler*> handlers = NetworkHandler::ForAgentHost(
        static_cast<DevToolsAgentHostImpl*>(agent_host_.get()));
    ASSERT_EQ(handlers.size(), 1u);
    handler_ = handlers.front();
    Enable();
  }

  void TearDown() override {
    if (handler_) {
      Detach();
    }
    agent_host_ = nullptr;
    RenderViewHostImplTestHarness::TearDown();
  }

  void Enable() {
    handler_->Enable(std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                     std::nullopt);
  }

  // Detaches the session, which destroys the handler.
  void Detach() {
    handler_ = nullptr;
    EXPECT_TRUE(agent_host_->DetachClient(&client_));
  }

  // Disables the Network domain of the handler.
  void Disable() { handler_->Disable(); }

  void Report(blink::mojom::DevToolsNetworkEventPtr event) {
    handler_->RendererReportedNetworkEvent(std::move(event));
  }

  // Returns the events that the client received after the last call.
  std::vector<base::DictValue> TakeEvents() {
    std::vector<base::DictValue> events;
    for (; next_message_ < client_.messages().size(); ++next_message_) {
      std::optional<base::DictValue> message = base::JSONReader::ReadDict(
          client_.messages()[next_message_], base::JSON_PARSE_RFC);
      EXPECT_TRUE(message);
      if (message && message->FindString("method")) {
        events.push_back(std::move(*message));
      }
    }
    return events;
  }

  // Returns the one event that the client received after the last call.
  base::DictValue TakeOneEvent() {
    std::vector<base::DictValue> events = TakeEvents();
    if (events.size() != 1u) {
      ADD_FAILURE() << "Expected 1 event, got " << events.size();
      return base::DictValue();
    }
    return std::move(events.front());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  scoped_refptr<DevToolsAgentHost> agent_host_;
  TestDevToolsClient client_;
  raw_ptr<NetworkHandler> handler_ = nullptr;
  size_t next_message_ = 0;
};

TEST_F(NetworkHandlerRendererReportTest, RequestWillBeSent) {
  auto event = MakeRequestWillBeSent("1", "https://a.test/page#fragment");
  auto& report = *event->get_request_will_be_sent();
  report.request->method = "POST";
  report.request->headers.push_back(
      network::mojom::HttpRawHeaderPair::New("Referer", "https://a.test/"));
  report.request->priority = net::HIGHEST;
  report.request->referrer_policy = network::mojom::ReferrerPolicy::kOrigin;
  report.request->has_post_data = true;
  report.request->post_data_entries.emplace_back(
      base::byte_span_from_cstring("body"));
  report.request->is_ad_related = true;
  report.request->mixed_content_type =
      blink::mojom::MixedContentContextType::kNotMixedContent;
  report.request->is_link_preload = true;
  report.request->is_same_site = false;
  report.render_blocking_behavior =
      blink::mojom::DevToolsRendererRenderBlockingBehavior::kNonBlocking;
  report.has_user_gesture = true;
  Report(std::move(event));

  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("Network.requestWillBeSent", *result.FindString("method"));
  const base::DictValue* params = result.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_EQ("1", *params->FindString("requestId"));
  EXPECT_EQ(LoaderToken().ToString(), *params->FindString("loaderId"));
  EXPECT_EQ("https://a.test/document", *params->FindString("documentURL"));
  EXPECT_EQ(2.0, params->FindDouble("timestamp"));
  EXPECT_EQ(1000.0, params->FindDouble("wallTime"));
  EXPECT_EQ("Fetch", *params->FindString("type"));
  EXPECT_EQ(FrameToken().ToString(), *params->FindString("frameId"));
  EXPECT_EQ(true, params->FindBool("hasUserGesture"));
  EXPECT_EQ(false, params->FindBool("redirectHasExtraInfo"));
  EXPECT_EQ("NonBlocking", *params->FindString("renderBlockingBehavior"));
  EXPECT_FALSE(params->contains("redirectResponse"));
  EXPECT_EQ("other", *params->FindStringByDottedPath("initiator.type"));

  const base::DictValue* request = params->FindDict("request");
  ASSERT_TRUE(request);
  EXPECT_EQ("https://a.test/page", *request->FindString("url"));
  EXPECT_EQ("#fragment", *request->FindString("urlFragment"));
  EXPECT_EQ("POST", *request->FindString("method"));
  EXPECT_EQ("https://a.test/",
            *request->FindStringByDottedPath("headers.Referer"));
  EXPECT_EQ("VeryHigh", *request->FindString("initialPriority"));
  EXPECT_EQ("origin", *request->FindString("referrerPolicy"));
  EXPECT_EQ(true, request->FindBool("hasPostData"));
  EXPECT_EQ("body", *request->FindString("postData"));
  const base::ListValue* entries = request->FindList("postDataEntries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(1u, entries->size());
  EXPECT_EQ("Ym9keQ==", *(*entries)[0].GetDict().FindString("bytes"));
  EXPECT_EQ(true, request->FindBool("isAdRelated"));
  EXPECT_EQ("none", *request->FindString("mixedContentType"));
  EXPECT_EQ(true, request->FindBool("isLinkPreload"));
  EXPECT_EQ(false, request->FindBool("isSameSite"));
}

// The optional fields of a request are absent when the report does not have
// them. A worker does not know isSameSite and mixedContentType.
TEST_F(NetworkHandlerRendererReportTest, RequestWithoutOptionalFields) {
  auto event = MakeRequestWillBeSent("1", "https://a.test/");
  event->get_request_will_be_sent()->frame_id = std::nullopt;
  Report(std::move(event));
  base::DictValue result = TakeOneEvent();
  const base::DictValue* params = result.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_FALSE(params->contains("frameId"));
  EXPECT_FALSE(params->contains("renderBlockingBehavior"));
  const base::DictValue* request = params->FindDict("request");
  ASSERT_TRUE(request);
  EXPECT_FALSE(request->contains("urlFragment"));
  EXPECT_FALSE(request->contains("hasPostData"));
  EXPECT_FALSE(request->contains("postData"));
  EXPECT_FALSE(request->contains("postDataEntries"));
  EXPECT_FALSE(request->contains("isAdRelated"));
  EXPECT_FALSE(request->contains("mixedContentType"));
  EXPECT_FALSE(request->contains("isLinkPreload"));
  EXPECT_FALSE(request->contains("isSameSite"));
  EXPECT_FALSE(request->contains("trustTokenParams"));
}

// ---- Other lifecycle events ----

TEST_F(NetworkHandlerRendererReportTest, DataReceived) {
  auto event = MakeDataReceived("1");
  event->get_data_received()->data =
      mojo_base::BigBuffer(std::vector<uint8_t>{'a', 'b', 'c'});
  Report(std::move(event));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("Network.dataReceived", *result.FindString("method"));
  const base::DictValue* params = result.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_EQ("1", *params->FindString("requestId"));
  EXPECT_EQ(4.0, params->FindDouble("timestamp"));
  EXPECT_EQ(10, params->FindInt("dataLength"));
  EXPECT_EQ(7, params->FindInt("encodedDataLength"));
  EXPECT_EQ("YWJj", *params->FindString("data"));

  Report(MakeDataReceived("1"));
  EXPECT_FALSE(TakeOneEvent().FindByDottedPath("params.data"));
}

TEST_F(NetworkHandlerRendererReportTest, LoadingFinished) {
  Report(MakeLoadingFinished("1"));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("Network.loadingFinished", *result.FindString("method"));
  const base::DictValue* params = result.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_EQ("1", *params->FindString("requestId"));
  EXPECT_EQ(5.0, params->FindDouble("timestamp"));
  EXPECT_EQ(130.0, params->FindDouble("encodedDataLength"));
  EXPECT_EQ(7.0, params->FindDouble("encodedBodyLength"));
}

TEST_F(NetworkHandlerRendererReportTest, LoadingFailed) {
  auto report = MakeLoadingFailedReport("1", net::ERR_CONNECTION_REFUSED);
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("Network.loadingFailed", *result.FindString("method"));
  const base::DictValue* params = result.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_EQ("1", *params->FindString("requestId"));
  EXPECT_EQ(5.0, params->FindDouble("timestamp"));
  EXPECT_EQ("Fetch", *params->FindString("type"));
  EXPECT_EQ("net::ERR_CONNECTION_REFUSED", *params->FindString("errorText"));
  EXPECT_EQ(false, params->FindBool("canceled"));
  EXPECT_FALSE(params->contains("blockedReason"));
  EXPECT_FALSE(params->contains("corsErrorStatus"));

  report = MakeLoadingFailedReport("2", net::ERR_ABORTED);
  report->canceled = true;
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  result = TakeOneEvent();
  EXPECT_EQ("net::ERR_ABORTED",
            *result.FindStringByDottedPath("params.errorText"));
  EXPECT_EQ(true, result.FindBoolByDottedPath("params.canceled"));

  report = MakeLoadingFailedReport("3", net::ERR_TEMPORARILY_THROTTLED);
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  result = TakeOneEvent();
  EXPECT_EQ(
      "Request throttled. Visit https://dev.chromium.org/throttling for more "
      "information.",
      *result.FindStringByDottedPath("params.errorText"));
}

TEST_F(NetworkHandlerRendererReportTest, LoadingFailedWithCorsError) {
  auto report = MakeLoadingFailedReport("1", net::ERR_FAILED);
  report->cors_error = blink::mojom::DevToolsRendererCorsError::New(
      network::mojom::CorsError::kMissingAllowOriginHeader, "parameter");
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("net::ERR_FAILED",
            *result.FindStringByDottedPath("params.errorText"));
  EXPECT_EQ("MissingAllowOriginHeader",
            *result.FindStringByDottedPath("params.corsErrorStatus.corsError"));
  EXPECT_EQ("parameter", *result.FindStringByDottedPath(
                             "params.corsErrorStatus.failedParameter"));
}

TEST_F(NetworkHandlerRendererReportTest, LoadingFailedBlockedByResponse) {
  auto report = MakeLoadingFailedReport("1", net::ERR_BLOCKED_BY_RESPONSE);
  report->blocked_by_response_reason =
      network::mojom::BlockedByResponseReason::kCorpNotSameOrigin;
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("net::ERR_BLOCKED_BY_RESPONSE.NotSameOrigin",
            *result.FindStringByDottedPath("params.errorText"));
  EXPECT_EQ("corp-not-same-origin",
            *result.FindStringByDottedPath("params.blockedReason"));
}

TEST_F(NetworkHandlerRendererReportTest, LoadingFailedBlockedByClient) {
  auto report = MakeLoadingFailedReport("1", net::ERR_BLOCKED_BY_CLIENT);
  report->extended_error_code =
      static_cast<int>(blink::ResourceRequestBlockedReason::kInspector);
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("net::ERR_BLOCKED_BY_CLIENT.Inspector",
            *result.FindStringByDottedPath("params.errorText"));
  EXPECT_EQ("inspector",
            *result.FindStringByDottedPath("params.blockedReason"));
}

// A request that Blink blocked before the start has an empty error text.
TEST_F(NetworkHandlerRendererReportTest, LoadingFailedBlockedBeforeStart) {
  auto report = MakeLoadingFailedReport("1", net::ERR_BLOCKED_BY_CLIENT);
  report->blocked_before_start = true;
  report->extended_error_code =
      static_cast<int>(blink::ResourceRequestBlockedReason::kCSP);
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  base::DictValue result = TakeOneEvent();
  const base::DictValue* params = result.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_EQ("", *params->FindString("errorText"));
  EXPECT_EQ(false, params->FindBool("canceled"));
  EXPECT_EQ("csp", *params->FindString("blockedReason"));
  EXPECT_FALSE(params->contains("corsErrorStatus"));
}

// The codes of a report come from a renderer. A code without a meaning must
// not stop the browser process.
TEST_F(NetworkHandlerRendererReportTest, LoadingFailedWithInvalidCodes) {
  const int kInvalidCodes[] = {
      -1,
      static_cast<int>(blink::ResourceRequestBlockedReason::kMax) + 1,
      static_cast<int>(blink::ResourceRequestBlockedReason::kConversionRequest),
  };
  for (int code : kInvalidCodes) {
    for (bool blocked_before_start : {false, true}) {
      SCOPED_TRACE(testing::Message()
                   << code << " blocked_before_start=" << blocked_before_start);
      auto report = MakeLoadingFailedReport("1", net::ERR_BLOCKED_BY_CLIENT);
      report->extended_error_code = code;
      report->blocked_before_start = blocked_before_start;
      Report(blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(
          std::move(report)));
      base::DictValue result = TakeOneEvent();
      EXPECT_EQ("other",
                *result.FindStringByDottedPath("params.blockedReason"));
    }
  }

  auto report = MakeLoadingFailedReport("1", 12345);
  report->extended_error_code = -7;
  Report(
      blink::mojom::DevToolsNetworkEvent::NewLoadingFailed(std::move(report)));
  EXPECT_TRUE(TakeOneEvent().FindStringByDottedPath("params.errorText"));
}

// The handler builds the CDP initiator and the CDP ad provenance from the
// typed fields of a report. Only the JavaScript stack of the initiator is CBOR.
TEST_F(NetworkHandlerRendererReportTest, InitiatorAndAdProvenance) {
  auto event = MakeRequestWillBeSent("1", "https://a.test/");
  auto& report = *event->get_request_will_be_sent();
  report.initiator->type = blink::mojom::DevToolsRendererInitiatorType::kScript;
  report.initiator->url = GURL("https://a.test/script.js");
  report.initiator->line_number = 3;
  report.initiator->column_number = 7;
  report.initiator->stack_cbor = mojo_base::BigBuffer(
      base::span<const uint8_t>(MakeStackTraceCbor("run")));
  auto ancestry = blink::mojom::DevToolsRendererAdAncestry::New();
  ancestry->ancestry_chain.push_back(
      blink::mojom::DevToolsRendererAdScriptIdentifier::New(
          "12", "debugger", "https://ads.test/ad.js"));
  ancestry->root_script_filterlist_rule = "||ads.test^";
  report.request->ad_provenance =
      blink::mojom::DevToolsRendererAdProvenance::New("||a.test^",
                                                      std::move(ancestry));
  Report(std::move(event));

  base::DictValue result = TakeOneEvent();
  const base::DictValue* initiator =
      result.FindDictByDottedPath("params.initiator");
  ASSERT_TRUE(initiator);
  EXPECT_EQ("script", *initiator->FindString("type"));
  EXPECT_EQ("https://a.test/script.js", *initiator->FindString("url"));
  EXPECT_EQ(3.0, initiator->FindDouble("lineNumber"));
  EXPECT_EQ(7.0, initiator->FindDouble("columnNumber"));
  const base::ListValue* call_frames =
      initiator->FindListByDottedPath("stack.callFrames");
  ASSERT_TRUE(call_frames);
  ASSERT_EQ(1u, call_frames->size());
  EXPECT_EQ("run", *(*call_frames)[0].GetDict().FindString("functionName"));

  const base::DictValue* provenance =
      result.FindDictByDottedPath("params.request.adProvenance");
  ASSERT_TRUE(provenance);
  EXPECT_EQ("||a.test^", *provenance->FindString("filterlistRule"));
  EXPECT_EQ("||ads.test^", *provenance->FindStringByDottedPath(
                               "adScriptAncestry.rootScriptFilterlistRule"));
  const base::ListValue* chain =
      provenance->FindListByDottedPath("adScriptAncestry.ancestryChain");
  ASSERT_TRUE(chain);
  ASSERT_EQ(1u, chain->size());
  const base::DictValue& script = (*chain)[0].GetDict();
  EXPECT_EQ("12", *script.FindString("scriptId"));
  EXPECT_EQ("debugger", *script.FindString("debuggerId"));
  EXPECT_EQ("https://ads.test/ad.js", *script.FindString("name"));
}

// An initiator and an ad provenance without optional fields.
TEST_F(NetworkHandlerRendererReportTest,
       InitiatorAndAdProvenanceWithoutOptionalFields) {
  auto event = MakeRequestWillBeSent("1", "https://a.test/");
  auto& report = *event->get_request_will_be_sent();
  report.initiator->type = blink::mojom::DevToolsRendererInitiatorType::kParser;
  report.request->ad_provenance =
      blink::mojom::DevToolsRendererAdProvenance::New();
  Report(std::move(event));

  base::DictValue result = TakeOneEvent();
  const base::DictValue* initiator =
      result.FindDictByDottedPath("params.initiator");
  ASSERT_TRUE(initiator);
  EXPECT_EQ("parser", *initiator->FindString("type"));
  EXPECT_EQ(1u, initiator->size());
  const base::DictValue* provenance =
      result.FindDictByDottedPath("params.request.adProvenance");
  ASSERT_TRUE(provenance);
  EXPECT_TRUE(provenance->empty());
}

// The stack of an initiator is CBOR bytes from a renderer. The handler omits
// a stack that is not valid, and it keeps the typed fields of the initiator.
TEST_F(NetworkHandlerRendererReportTest, MalformedInitiatorStack) {
  // Bytes that are not CBOR.
  const std::vector<uint8_t> not_cbor = {0xff, 0x00, 0x01};
  // An object without the mandatory `callFrames` of a stack trace.
  const std::vector<uint8_t> no_call_frames =
      Network::AdProvenance::Create().Build()->Serialize();
  // A stack trace with a string that is not UTF-8.
  const std::vector<uint8_t> not_utf8 = MakeStackTraceCbor("caf\xe9");

  for (const auto& cbor : {not_cbor, no_call_frames, not_utf8}) {
    auto event = MakeRequestWillBeSent("1", "https://a.test/");
    auto& initiator = *event->get_request_will_be_sent()->initiator;
    initiator.type = blink::mojom::DevToolsRendererInitiatorType::kScript;
    initiator.stack_cbor =
        mojo_base::BigBuffer(base::span<const uint8_t>(cbor));
    Report(std::move(event));
    base::DictValue result = TakeOneEvent();
    EXPECT_EQ("script",
              *result.FindStringByDottedPath("params.initiator.type"));
    EXPECT_FALSE(result.FindByDottedPath("params.initiator.stack"));
  }
}

// A deeply nested stack trace would exceed crdtp's CBOR stack limit (300) when
// wrapped inside notification -> params -> initiator -> stack. The handler
// omits the stack and delivers the notification cleanly.
TEST_F(NetworkHandlerRendererReportTest, DeeplyNestedInitiatorStack) {
  auto stack = Runtime::StackTrace::Create()
                   .SetCallFrames(
                       std::make_unique<protocol::Array<Runtime::CallFrame>>())
                   .Build();
  // 297 parent levels plus the leaf callFrames array gives depth 298: valid
  // standalone CBOR (<= 300), but 301 (> 300) inside the CDP notification.
  for (int i = 0; i < 296; ++i) {
    stack = Runtime::StackTrace::Create()
                .SetCallFrames(
                    std::make_unique<protocol::Array<Runtime::CallFrame>>())
                .SetParent(std::move(stack))
                .Build();
  }
  const std::vector<uint8_t> deep_cbor = stack->Serialize();

  auto event = MakeRequestWillBeSent("1", "https://a.test/");
  auto& initiator = *event->get_request_will_be_sent()->initiator;
  initiator.type = blink::mojom::DevToolsRendererInitiatorType::kScript;
  initiator.stack_cbor =
      mojo_base::BigBuffer(base::span<const uint8_t>(deep_cbor));
  Report(std::move(event));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("script", *result.FindStringByDottedPath("params.initiator.type"));
  EXPECT_FALSE(result.FindByDottedPath("params.initiator.stack"));
}

// The strings of an ad provenance come from a renderer. The handler makes
// them valid UTF-8.
TEST_F(NetworkHandlerRendererReportTest, SanitizesStringsOfAdProvenance) {
  auto event = MakeRequestWillBeSent("1", "https://a.test/");
  auto ancestry = blink::mojom::DevToolsRendererAdAncestry::New();
  ancestry->ancestry_chain.push_back(
      blink::mojom::DevToolsRendererAdScriptIdentifier::New("1", "2",
                                                            "caf\xe9"));
  event->get_request_will_be_sent()->request->ad_provenance =
      blink::mojom::DevToolsRendererAdProvenance::New("caf\xe9",
                                                      std::move(ancestry));
  Report(std::move(event));

  base::DictValue result = TakeOneEvent();
  const base::DictValue* provenance =
      result.FindDictByDottedPath("params.request.adProvenance");
  ASSERT_TRUE(provenance);
  EXPECT_EQ("caf\xc3\xa9", *provenance->FindString("filterlistRule"));
  const base::ListValue* chain =
      provenance->FindListByDottedPath("adScriptAncestry.ancestryChain");
  ASSERT_TRUE(chain);
  ASSERT_EQ(1u, chain->size());
  EXPECT_EQ("caf\xc3\xa9", *(*chain)[0].GetDict().FindString("name"));
}

// The browser process builds postData from the entries of the report. The
// text is the bytes of all entries, as UTF-8, or as Latin-1 when the bytes
// are not UTF-8.
TEST_F(NetworkHandlerRendererReportTest, PostDataFromEntries) {
  auto event = MakeRequestWillBeSent("1", "https://a.test/");
  auto& request = *event->get_request_will_be_sent()->request;
  request.has_post_data = true;
  request.post_data_entries.emplace_back(base::byte_span_from_cstring("a="));
  request.post_data_entries.emplace_back(base::byte_span_from_cstring("b"));
  Report(std::move(event));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("a=b", *result.FindStringByDottedPath("params.request.postData"));
  const base::ListValue* entries =
      result.FindListByDottedPath("params.request.postDataEntries");
  ASSERT_TRUE(entries);
  EXPECT_EQ(2u, entries->size());

  event = MakeRequestWillBeSent("2", "https://a.test/");
  auto& latin1_request = *event->get_request_will_be_sent()->request;
  latin1_request.has_post_data = true;
  latin1_request.post_data_entries.emplace_back(
      base::byte_span_from_cstring("caf\xe9"));
  Report(std::move(event));
  result = TakeOneEvent();
  EXPECT_EQ("caf\xc3\xa9",
            *result.FindStringByDottedPath("params.request.postData"));

  // A body that the renderer does not report (it is not in memory, or it is
  // too large) has no entries.
  event = MakeRequestWillBeSent("3", "https://a.test/");
  event->get_request_will_be_sent()->request->has_post_data = true;
  Report(std::move(event));
  result = TakeOneEvent();
  EXPECT_EQ(true, result.FindBoolByDottedPath("params.request.hasPostData"));
  EXPECT_FALSE(result.FindByDottedPath("params.request.postData"));
  EXPECT_FALSE(result.FindByDottedPath("params.request.postDataEntries"));
}

// A handler that is not enabled sends no event for a report.
TEST_F(NetworkHandlerRendererReportTest, DisabledHandlerIgnoresReports) {
  Disable();
  Report(MakeRequestWillBeSent("1", "https://a.test/"));
  Report(MakeLoadingFinished("1"));
  EXPECT_TRUE(TakeEvents().empty());
}

TEST_F(NetworkHandlerRendererReportTest, PriorityChangedAndServedFromCache) {
  auto priority = blink::mojom::DevToolsRendererPriorityChanged::New();
  priority->request_id = "1";
  priority->priority = net::LOWEST;
  priority->timestamp = base::TimeTicks() + base::Seconds(6);
  Report(blink::mojom::DevToolsNetworkEvent::NewPriorityChanged(
      std::move(priority)));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ("Network.resourceChangedPriority", *result.FindString("method"));
  EXPECT_EQ("1", *result.FindStringByDottedPath("params.requestId"));
  EXPECT_EQ("Low", *result.FindStringByDottedPath("params.newPriority"));
  EXPECT_EQ(6.0, result.FindDoubleByDottedPath("params.timestamp"));

  Report(blink::mojom::DevToolsNetworkEvent::NewRequestServedFromCache(
      blink::mojom::DevToolsRendererRequestServedFromCache::New("1")));
  result = TakeOneEvent();
  EXPECT_EQ("Network.requestServedFromCache", *result.FindString("method"));
  EXPECT_EQ("1", *result.FindStringByDottedPath("params.requestId"));
}

}  // namespace
}  // namespace content::protocol
