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
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "content/browser/devtools/devtools_agent_host_impl.h"
#include "content/browser/devtools/protocol/network_event_builders.h"
#include "content/browser/devtools/protocol/runtime.h"
#include "content/browser/devtools/worklet_devtools_agent_host.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/child_process_id_util.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "net/cert/cert_status_flags.h"
#include "net/cert/x509_certificate.h"
#include "net/http/alternate_protocol_usage.h"
#include "net/http/http_version.h"
#include "net/ssl/ssl_connection_status_flags.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "services/network/network_service.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/originating_process_id.h"
#include "services/network/public/mojom/blocked_by_response_reason.mojom.h"
#include "services/network/public/mojom/cors.mojom.h"
#include "services/network/public/mojom/devtools_observer.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/http_raw_headers.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/referrer_policy.mojom.h"
#include "services/network/public/mojom/service_worker_router_info.mojom.h"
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
  DevToolsAgentHost& agent_host() { return *agent_host_; }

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

blink::mojom::DevToolsRendererResponsePtr MakeRendererResponse(
    const std::string& url) {
  auto response = blink::mojom::DevToolsRendererResponse::New();
  response->url = GURL(url);
  response->status_code = 200;
  response->status_text = "OK";
  response->mime_type = "text/html";
  response->charset = "utf-8";
  response->encoded_data_length = 123;
  return response;
}

blink::mojom::DevToolsNetworkEventPtr MakeResponseReceived(
    const std::string& request_id,
    blink::mojom::DevToolsRendererResponsePtr response) {
  auto report = blink::mojom::DevToolsRendererResponseReceived::New();
  report->request_id = request_id;
  report->loader_id = LoaderToken();
  report->frame_id = FrameToken();
  report->resource_type = blink::mojom::DevToolsRendererResourceType::kFetch;
  report->response = std::move(response);
  report->has_extra_info = true;
  report->timestamp = base::TimeTicks() + base::Seconds(3);
  return blink::mojom::DevToolsNetworkEvent::NewResponseReceived(
      std::move(report));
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

// The data of a record that the network service sends.
network::mojom::DevToolsResponseRecordPtr MakeRecord() {
  auto record = network::mojom::DevToolsResponseRecord::New();
  record->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 443);
  record->alpn_negotiated_protocol = "h2";
  record->connection_reused = true;
  record->connection_id = 42;
  record->alternate_protocol_usage =
      net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_WON_RACE;
  net::SSLInfo ssl_info;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_3,
                                     &ssl_info.connection_status);
  // TLS_AES_128_GCM_SHA256.
  net::SSLConnectionStatusSetCipherSuite(0x1301, &ssl_info.connection_status);
  record->ssl_info = std::move(ssl_info);
  return record;
}

// A harness with an enabled NetworkHandler of a frame target.
// kDevToolsNetworkEventsInBrowser is enabled by default.
class NetworkHandlerRendererReportTest : public RenderViewHostImplTestHarness {
 protected:
  explicit NetworkHandlerRendererReportTest(bool enable_feature = true) {
    if (enable_feature) {
      feature_list_.InitAndEnableFeature(
          network::features::kDevToolsNetworkEventsInBrowser);
    } else {
      feature_list_.InitAndDisableFeature(
          network::features::kDevToolsNetworkEventsInBrowser);
    }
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

  NetworkHandler& handler() { return *handler_; }
  DevToolsAgentHost& agent_host() { return *agent_host_; }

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

  // Handles `record` as a record that the network service sent for a
  // response to the renderer process of the target.
  void AddRecord(const std::string& request_id,
                 const std::string& url,
                 const network::mojom::DevToolsResponseRecord& record) {
    NetworkHandler::OnResponseRecordForTesting(
        main_test_rfh()->GetProcess()->GetID(), request_id, GURL(url),
        record.Clone());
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

// The response of a report that has a record gets all connection and security
// fields from the record.
TEST_F(NetworkHandlerRendererReportTest, ResponseWithRecord) {
  auto record = MakeRecord();
  const std::string subject_name =
      record->ssl_info->cert->subject().common_name;
  AddRecord("1", "https://a.test/page", *record);

  auto response = MakeRendererResponse("https://a.test/page#fragment");
  Report(MakeResponseReceived("1", std::move(response)));

  base::DictValue event = TakeOneEvent();
  EXPECT_EQ("Network.responseReceived", *event.FindString("method"));
  const base::DictValue* params = event.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_EQ("1", *params->FindString("requestId"));
  EXPECT_EQ(LoaderToken().ToString(), *params->FindString("loaderId"));
  EXPECT_EQ(FrameToken().ToString(), *params->FindString("frameId"));
  EXPECT_EQ("Fetch", *params->FindString("type"));
  EXPECT_EQ(3.0, params->FindDouble("timestamp"));
  EXPECT_EQ(true, params->FindBool("hasExtraInfo"));

  const base::DictValue* result = params->FindDict("response");
  ASSERT_TRUE(result);
  // The fields from the report.
  EXPECT_EQ("https://a.test/page", *result->FindString("url"));
  EXPECT_EQ(200, result->FindInt("status"));
  EXPECT_EQ("OK", *result->FindString("statusText"));
  EXPECT_EQ("text/html", *result->FindString("mimeType"));
  EXPECT_EQ("utf-8", *result->FindString("charset"));
  EXPECT_EQ(123.0, result->FindDouble("encodedDataLength"));
  // The fields from the record.
  EXPECT_EQ("secure", *result->FindString("securityState"));
  EXPECT_EQ("1.2.3.4", *result->FindString("remoteIPAddress"));
  EXPECT_EQ(443, result->FindInt("remotePort"));
  EXPECT_EQ("h2", *result->FindString("protocol"));
  EXPECT_EQ(true, result->FindBool("connectionReused"));
  EXPECT_EQ(42.0, result->FindDouble("connectionId"));
  EXPECT_EQ("alternativeJobWonRace",
            *result->FindString("alternateProtocolUsage"));
  const base::DictValue* security_details = result->FindDict("securityDetails");
  ASSERT_TRUE(security_details);
  EXPECT_EQ("TLS 1.3", *security_details->FindString("protocol"));
  EXPECT_EQ("AES_128_GCM", *security_details->FindString("cipher"));
  EXPECT_EQ(subject_name, *security_details->FindString("subjectName"));
}

// The response of a report without a record has no connection and no
// security field. The top-level fields match the report, and the response URL
// has no fragment.
TEST_F(NetworkHandlerRendererReportTest, ResponseWithoutRecord) {
  Report(MakeResponseReceived(
      "1", MakeRendererResponse("https://a.test/page#frag")));

  base::DictValue event = TakeOneEvent();
  EXPECT_EQ("Network.responseReceived", *event.FindString("method"));
  const base::DictValue* params = event.FindDict("params");
  ASSERT_TRUE(params);
  EXPECT_EQ("1", *params->FindString("requestId"));
  EXPECT_EQ(LoaderToken().ToString(), *params->FindString("loaderId"));
  EXPECT_EQ(3.0, params->FindDouble("timestamp"));
  EXPECT_EQ("Fetch", *params->FindString("type"));
  EXPECT_EQ(true, params->FindBool("hasExtraInfo"));
  EXPECT_EQ(FrameToken().ToString(), *params->FindString("frameId"));

  const base::DictValue* result = params->FindDict("response");
  ASSERT_TRUE(result);
  EXPECT_EQ("https://a.test/page", *result->FindString("url"));
  EXPECT_EQ(200, result->FindInt("status"));
  EXPECT_EQ("OK", *result->FindString("statusText"));
  EXPECT_EQ("unknown", *result->FindString("securityState"));
  EXPECT_EQ(false, result->FindBool("connectionReused"));
  EXPECT_EQ(0.0, result->FindDouble("connectionId"));
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("remotePort"));
  EXPECT_FALSE(result->contains("protocol"));
  EXPECT_FALSE(result->contains("alternateProtocolUsage"));
  EXPECT_FALSE(result->contains("securityDetails"));
}

// A requestWillBeSent report with a redirect_response populates
// redirectResponse in the CDP event and strips the fragment from its URL.
TEST_F(NetworkHandlerRendererReportTest,
       RequestWillBeSentWithRedirectResponse) {
  auto redirect = MakeRendererResponse("https://a.test/start#frag");
  redirect->status_code = 302;
  redirect->status_text = "Found";
  Report(
      MakeRequestWillBeSent("1", "https://a.test/final", std::move(redirect)));

  base::DictValue event = TakeOneEvent();
  EXPECT_EQ("Network.requestWillBeSent", *event.FindString("method"));
  EXPECT_EQ("https://a.test/final",
            *event.FindStringByDottedPath("params.request.url"));
  const base::DictValue* result =
      event.FindDictByDottedPath("params.redirectResponse");
  ASSERT_TRUE(result);
  EXPECT_EQ("https://a.test/start", *result->FindString("url"));
  EXPECT_EQ(302, result->FindInt("status"));
  EXPECT_EQ("Found", *result->FindString("statusText"));
  EXPECT_EQ("unknown", *result->FindString("securityState"));
  EXPECT_EQ(false, result->FindBool("connectionReused"));
  EXPECT_EQ(0.0, result->FindDouble("connectionId"));
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("remotePort"));
  EXPECT_FALSE(result->contains("protocol"));
  EXPECT_FALSE(result->contains("securityDetails"));
}

// A record of a different request or of a different URL is not used.
TEST_F(NetworkHandlerRendererReportTest, RecordOfOtherResponseIsNotUsed) {
  auto record = MakeRecord();
  AddRecord("1", "https://a.test/other", *record);
  AddRecord("2", "https://a.test/", *record);

  Report(MakeResponseReceived("1", MakeRendererResponse("https://a.test/")));
  base::DictValue event = TakeOneEvent();
  EXPECT_FALSE(event.FindByDottedPath("params.response.securityDetails"));
  EXPECT_FALSE(event.FindByDottedPath("params.response.protocol"));
}

// The security state of a URL that is not cryptographic does not depend on a
// record.
TEST_F(NetworkHandlerRendererReportTest, SecurityStateOfNonCryptographicUrl) {
  Report(MakeResponseReceived("1", MakeRendererResponse("http://a.test/")));
  EXPECT_EQ("insecure", *TakeOneEvent().FindStringByDottedPath(
                            "params.response.securityState"));
  Report(MakeResponseReceived("2", MakeRendererResponse("http://localhost/")));
  EXPECT_EQ("secure", *TakeOneEvent().FindStringByDottedPath(
                          "params.response.securityState"));
  Report(MakeResponseReceived("3", MakeRendererResponse("data:text/plain,a")));
  EXPECT_EQ("secure", *TakeOneEvent().FindStringByDottedPath(
                          "params.response.securityState"));
}

// The renderer can report that it has no security style for a response. The
// security state of a URL that is not cryptographic is then `unknown`.
TEST_F(NetworkHandlerRendererReportTest, SecurityStateUnknown) {
  auto response = MakeRendererResponse("http://localhost/");
  response->security_state_unknown = true;
  Report(MakeResponseReceived("1", std::move(response)));
  EXPECT_EQ("unknown", *TakeOneEvent().FindStringByDottedPath(
                           "params.response.securityState"));

  response = MakeRendererResponse("data:text/plain,a");
  response->security_state_unknown = true;
  Report(MakeResponseReceived("2", std::move(response)));
  EXPECT_EQ("unknown", *TakeOneEvent().FindStringByDottedPath(
                           "params.response.securityState"));
}

// The renderer cannot change the security state of a cryptographic URL that
// has a record.
TEST_F(NetworkHandlerRendererReportTest,
       SecurityStateUnknownDoesNotApplyToCryptographicUrl) {
  AddRecord("1", "https://a.test/", *MakeRecord());
  auto response = MakeRendererResponse("https://a.test/");
  response->security_state_unknown = true;
  Report(MakeResponseReceived("1", std::move(response)));
  EXPECT_EQ("secure", *TakeOneEvent().FindStringByDottedPath(
                          "params.response.securityState"));
}

// A response without a record from a URL that is not HTTP or HTTPS has the
// scheme of the URL as its protocol.
TEST_F(NetworkHandlerRendererReportTest, ProtocolOfNonHttpUrl) {
  Report(MakeResponseReceived("1", MakeRendererResponse("data:text/plain,a")));
  EXPECT_EQ("data",
            *TakeOneEvent().FindStringByDottedPath("params.response.protocol"));
  Report(MakeResponseReceived(
      "2", MakeRendererResponse("blob:https://a.test/8f3c1f0a")));
  EXPECT_EQ("blob",
            *TakeOneEvent().FindStringByDottedPath("params.response.protocol"));
  Report(MakeResponseReceived("3", MakeRendererResponse("http://a.test/")));
  EXPECT_FALSE(TakeOneEvent().FindByDottedPath("params.response.protocol"));
}

TEST_F(NetworkHandlerRendererReportTest, SecurityStateWithCertificateError) {
  auto record = MakeRecord();
  record->ssl_info->cert_status = net::CERT_STATUS_DATE_INVALID;
  AddRecord("1", "https://a.test/", *record);
  auto response = MakeRendererResponse("https://a.test/");
  Report(MakeResponseReceived("1", std::move(response)));
  base::DictValue event = TakeOneEvent();
  EXPECT_EQ("insecure",
            *event.FindStringByDottedPath("params.response.securityState"));
  EXPECT_TRUE(event.FindDictByDottedPath("params.response.securityDetails"));
}

// A record without SSL info (a plain HTTP response, or a response from the
// HTTP cache without a certificate) gives the connection fields only.
TEST_F(NetworkHandlerRendererReportTest, RecordWithoutSslInfo) {
  auto record = network::mojom::DevToolsResponseRecord::New();
  record->remote_endpoint =
      net::IPEndPoint(net::IPAddress::IPv6Localhost(), 80);
  record->http_version = net::HttpVersion(1, 1);
  record->alternate_protocol_usage =
      net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_UNSPECIFIED_REASON;
  AddRecord("1", "https://a.test/", *record);
  AddRecord("2", "http://a.test/", *record);

  auto response = MakeRendererResponse("https://a.test/");
  Report(MakeResponseReceived("1", std::move(response)));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("unknown", *result->FindString("securityState"));
  EXPECT_FALSE(result->contains("securityDetails"));
  EXPECT_EQ("[::1]", *result->FindString("remoteIPAddress"));
  EXPECT_EQ(80, result->FindInt("remotePort"));
  EXPECT_EQ("http/1.1", *result->FindString("protocol"));
  EXPECT_EQ(false, result->FindBool("connectionReused"));
  EXPECT_EQ(0.0, result->FindDouble("connectionId"));
  // The usage is not in the event when the reason is not specified.
  EXPECT_FALSE(result->contains("alternateProtocolUsage"));

  response = MakeRendererResponse("http://a.test/");
  Report(MakeResponseReceived("2", std::move(response)));
  event = TakeOneEvent();
  EXPECT_EQ("insecure",
            *event.FindStringByDottedPath("params.response.securityState"));
  EXPECT_EQ("http/1.1",
            *event.FindStringByDottedPath("params.response.protocol"));
}

// A record without a remote endpoint (a response from the HTTP cache) gives no
// remoteIPAddress and no remotePort.
TEST_F(NetworkHandlerRendererReportTest, RecordWithoutRemoteEndpoint) {
  auto record = network::mojom::DevToolsResponseRecord::New();
  AddRecord("1", "http://a.test/", *record);
  auto response = MakeRendererResponse("http://a.test/");
  Report(MakeResponseReceived("1", std::move(response)));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("remotePort"));
  EXPECT_EQ("http", *result->FindString("protocol"));
}

// The fields of a response that come from the report only.
TEST_F(NetworkHandlerRendererReportTest, ResponseFieldsFromReport) {
  auto response = MakeRendererResponse("http://a.test/");
  response->headers.push_back(
      network::mojom::HttpRawHeaderPair::New("Content-Type", "text/html"));
  response->headers.push_back(
      network::mojom::HttpRawHeaderPair::New("X-Latin1", "caf\xe9"));
  response->from_disk_cache = true;
  response->from_prefetch_cache = true;
  response->from_early_hints = true;
  response->service_worker_response_source =
      network::mojom::FetchResponseSource::kCacheStorage;
  response->cache_storage_cache_name = "cache";
  response->service_worker_router_info =
      network::mojom::ServiceWorkerRouterInfo::New();
  response->service_worker_router_info->rule_id_matched = 7;
  response->service_worker_router_info->matched_source_type =
      network::mojom::ServiceWorkerRouterSourceType::kCache;
  response->service_worker_router_info->actual_source_type =
      network::mojom::ServiceWorkerRouterSourceType::kNetwork;
  response->response_time = base::Time::FromMillisecondsSinceUnixEpoch(5000);
  net::LoadTimingInfo timing;
  timing.request_start = base::TimeTicks() + base::Seconds(10);
  timing.proxy_resolve_start = timing.request_start + base::Milliseconds(1);
  timing.connect_timing.connect_start =
      timing.request_start + base::Milliseconds(2);
  timing.send_start = timing.request_start + base::Milliseconds(3);
  timing.service_worker_start_time =
      timing.request_start + base::Milliseconds(4);
  timing.service_worker_ready_time =
      timing.request_start + base::Milliseconds(5);
  timing.service_worker_fetch_start =
      timing.request_start + base::Milliseconds(6);
  timing.service_worker_respond_with_settled =
      timing.request_start + base::Milliseconds(7);
  timing.service_worker_router_evaluation_start =
      timing.request_start + base::Milliseconds(8);
  timing.service_worker_cache_lookup_start =
      timing.request_start + base::Milliseconds(9);
  timing.push_start = base::TimeTicks() + base::Seconds(20);
  // The end of the headers is not set. The event has the timing anyway, as
  // the event of Blink has.
  response->timing = timing;
  Report(MakeResponseReceived("1", std::move(response)));

  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  const base::DictValue* headers = result->FindDict("headers");
  ASSERT_TRUE(headers);
  EXPECT_EQ("text/html", *headers->FindString("Content-Type"));
  // A header value that is not UTF-8 is read as Latin-1.
  EXPECT_EQ("caf\xc3\xa9", *headers->FindString("X-Latin1"));
  EXPECT_EQ(true, result->FindBool("fromDiskCache"));
  EXPECT_EQ(true, result->FindBool("fromPrefetchCache"));
  EXPECT_EQ(true, result->FindBool("fromEarlyHints"));
  EXPECT_EQ(true, result->FindBool("fromServiceWorker"));
  EXPECT_EQ("cache-storage",
            *result->FindString("serviceWorkerResponseSource"));
  EXPECT_EQ("cache", *result->FindString("cacheStorageCacheName"));
  EXPECT_EQ(5000.0, result->FindDouble("responseTime"));
  const base::DictValue* router_info =
      result->FindDict("serviceWorkerRouterInfo");
  ASSERT_TRUE(router_info);
  EXPECT_EQ(7, router_info->FindInt("ruleIdMatched"));
  EXPECT_EQ("cache", *router_info->FindString("matchedSourceType"));
  EXPECT_EQ("network", *router_info->FindString("actualSourceType"));

  const base::DictValue* timing_result = result->FindDict("timing");
  ASSERT_TRUE(timing_result);
  EXPECT_EQ(10.0, timing_result->FindDouble("requestTime"));
  EXPECT_EQ(1.0, timing_result->FindDouble("proxyStart"));
  EXPECT_EQ(-1.0, timing_result->FindDouble("proxyEnd"));
  EXPECT_EQ(-1.0, timing_result->FindDouble("dnsStart"));
  EXPECT_EQ(2.0, timing_result->FindDouble("connectStart"));
  EXPECT_EQ(3.0, timing_result->FindDouble("sendStart"));
  EXPECT_EQ(4.0, timing_result->FindDouble("workerStart"));
  EXPECT_EQ(5.0, timing_result->FindDouble("workerReady"));
  EXPECT_EQ(6.0, timing_result->FindDouble("workerFetchStart"));
  EXPECT_EQ(7.0, timing_result->FindDouble("workerRespondWithSettled"));
  EXPECT_EQ(8.0, timing_result->FindDouble("workerRouterEvaluationStart"));
  EXPECT_EQ(9.0, timing_result->FindDouble("workerCacheLookupStart"));
  // Blink reports the push times in seconds, and not relative to the request.
  EXPECT_EQ(20.0, timing_result->FindDouble("pushStart"));
  EXPECT_EQ(0.0, timing_result->FindDouble("pushEnd"));
  EXPECT_EQ(-1.0, timing_result->FindDouble("receiveHeadersEnd"));
}

// The optional fields of a response are absent when the report does not have
// them.
TEST_F(NetworkHandlerRendererReportTest, ResponseWithoutOptionalFields) {
  Report(MakeResponseReceived("1", MakeRendererResponse("http://a.test/")));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ(false, result->FindBool("fromDiskCache"));
  EXPECT_EQ(false, result->FindBool("fromPrefetchCache"));
  EXPECT_EQ(false, result->FindBool("fromServiceWorker"));
  EXPECT_FALSE(result->contains("fromEarlyHints"));
  EXPECT_FALSE(result->contains("serviceWorkerResponseSource"));
  EXPECT_FALSE(result->contains("cacheStorageCacheName"));
  EXPECT_FALSE(result->contains("serviceWorkerRouterInfo"));
  EXPECT_FALSE(result->contains("responseTime"));
  EXPECT_FALSE(result->contains("timing"));
}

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

// The redirect response of requestWillBeSent uses the record of its own URL.
// The final response uses a different record of the same request.
TEST_F(NetworkHandlerRendererReportTest, RedirectChainHasOneRecordForEachHop) {
  auto hop_record = MakeRecord();
  hop_record->alpn_negotiated_protocol = "h3";
  hop_record->remote_endpoint =
      net::IPEndPoint(net::IPAddress(5, 6, 7, 8), 8443);
  AddRecord("1", "https://a.test/hop", *hop_record);
  AddRecord("1", "https://b.test/final", *MakeRecord());

  Report(MakeRequestWillBeSent("1", "https://a.test/hop"));
  TakeEvents();

  auto redirect = MakeRendererResponse("https://a.test/hop");
  redirect->status_code = 302;
  auto event =
      MakeRequestWillBeSent("1", "https://b.test/final", std::move(redirect));
  event->get_request_will_be_sent()->redirect_has_extra_info = true;
  Report(std::move(event));
  base::DictValue result = TakeOneEvent();
  EXPECT_EQ(true, result.FindBoolByDottedPath("params.redirectHasExtraInfo"));
  const base::DictValue* redirect_response =
      result.FindDictByDottedPath("params.redirectResponse");
  ASSERT_TRUE(redirect_response);
  EXPECT_EQ(302, redirect_response->FindInt("status"));
  EXPECT_EQ("h3", *redirect_response->FindString("protocol"));
  EXPECT_EQ("5.6.7.8", *redirect_response->FindString("remoteIPAddress"));
  EXPECT_EQ(8443, redirect_response->FindInt("remotePort"));
  EXPECT_EQ("secure", *redirect_response->FindString("securityState"));
  EXPECT_TRUE(redirect_response->FindDict("securityDetails"));

  auto response = MakeRendererResponse("https://b.test/final");
  Report(MakeResponseReceived("1", std::move(response)));
  result = TakeOneEvent();
  EXPECT_EQ("h2", *result.FindStringByDottedPath("params.response.protocol"));
  EXPECT_EQ("1.2.3.4",
            *result.FindStringByDottedPath("params.response.remoteIPAddress"));
}

// requestWillBeSent does not wait for the record of its redirect response.
TEST_F(NetworkHandlerRendererReportTest, RedirectResponseDoesNotWaitForRecord) {
  Report(MakeRequestWillBeSent("1", "https://a.test/hop"));
  auto redirect = MakeRendererResponse("https://a.test/hop");
  Report(
      MakeRequestWillBeSent("1", "https://b.test/final", std::move(redirect)));
  std::vector<base::DictValue> events = TakeEvents();
  ASSERT_EQ(2u, events.size());
  const base::DictValue* redirect_response =
      events[1].FindDictByDottedPath("params.redirectResponse");
  ASSERT_TRUE(redirect_response);
  EXPECT_EQ("unknown", *redirect_response->FindString("securityState"));
  EXPECT_FALSE(redirect_response->contains("protocol"));
  EXPECT_FALSE(redirect_response->contains("securityDetails"));

  // A record that arrives after the report makes no event.
  AddRecord("1", "https://a.test/hop", *MakeRecord());
  EXPECT_TRUE(TakeEvents().empty());
}

// A memory cache hit uses the record of the request that loaded the resource.
TEST_F(NetworkHandlerRendererReportTest, MemoryCacheHitUsesRecordOfOriginal) {
  AddRecord("1", "https://a.test/image", *MakeRecord());

  auto response = MakeRendererResponse("https://a.test/image");
  response->original_request_id = "1";
  // The request id of the hit has no record.
  Report(MakeResponseReceived("2", std::move(response)));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("secure", *result->FindString("securityState"));
  EXPECT_EQ("h2", *result->FindString("protocol"));
  EXPECT_EQ("1.2.3.4", *result->FindString("remoteIPAddress"));
  EXPECT_EQ(true, result->FindBool("connectionReused"));
  EXPECT_EQ(42.0, result->FindDouble("connectionId"));
  EXPECT_TRUE(result->FindDict("securityDetails"));
}

// A renderer cannot get the record of one URL for a different URL.
TEST_F(NetworkHandlerRendererReportTest, MemoryCacheHitNeedsEqualUrl) {
  AddRecord("1", "https://a.test/image", *MakeRecord());

  auto response = MakeRendererResponse("https://b.test/image");
  response->original_request_id = "1";
  Report(MakeResponseReceived("2", std::move(response)));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("unknown", *result->FindString("securityState"));
  EXPECT_FALSE(result->contains("protocol"));
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("securityDetails"));
}

// A memory cache hit gets no connection and no security field when the
// request that loaded the resource has no record.
TEST_F(NetworkHandlerRendererReportTest,
       MemoryCacheHitWithoutRecordOfOriginal) {
  auto response = MakeRendererResponse("https://a.test/image");
  response->original_request_id = "1";
  Report(MakeResponseReceived("2", std::move(response)));
  base::DictValue event = TakeOneEvent();
  EXPECT_EQ("unknown",
            *event.FindStringByDottedPath("params.response.securityState"));
  EXPECT_FALSE(event.FindByDottedPath("params.response.protocol"));
}

// ---- No wait for a record ----

// The handler sends each event when its report arrives, in the order of the
// reports. A response whose record is not here has no connection and no
// security field. A record that arrives after the report makes no event.
TEST_F(NetworkHandlerRendererReportTest, RecordAfterReportIsNotUsed) {
  Report(MakeRequestWillBeSent("1", "https://a.test/"));
  auto response = MakeRendererResponse("https://a.test/");
  Report(MakeResponseReceived("1", std::move(response)));
  Report(MakeDataReceived("1"));
  Report(MakeRequestWillBeSent("2", "https://a.test/2"));
  Report(MakeLoadingFinished("1"));

  std::vector<base::DictValue> events = TakeEvents();
  ASSERT_EQ(5u, events.size());
  EXPECT_EQ("Network.requestWillBeSent", *events[0].FindString("method"));
  EXPECT_EQ("1", *events[0].FindStringByDottedPath("params.requestId"));
  EXPECT_EQ("Network.responseReceived", *events[1].FindString("method"));
  EXPECT_EQ("unknown",
            *events[1].FindStringByDottedPath("params.response.securityState"));
  EXPECT_FALSE(events[1].FindByDottedPath("params.response.protocol"));
  EXPECT_FALSE(events[1].FindByDottedPath("params.response.remoteIPAddress"));
  EXPECT_FALSE(events[1].FindByDottedPath("params.response.securityDetails"));
  EXPECT_EQ("Network.dataReceived", *events[2].FindString("method"));
  EXPECT_EQ("Network.requestWillBeSent", *events[3].FindString("method"));
  EXPECT_EQ("2", *events[3].FindStringByDottedPath("params.requestId"));
  EXPECT_EQ("Network.loadingFinished", *events[4].FindString("method"));

  AddRecord("1", "https://a.test/", *MakeRecord());
  EXPECT_TRUE(TakeEvents().empty());
}

// Network.disable drops the records. A disabled handler ignores reports and
// records.
TEST_F(NetworkHandlerRendererReportTest, DisableDropsRecords) {
  AddRecord("1", "https://a.test/", *MakeRecord());
  handler().Disable();

  AddRecord("2", "https://a.test/2", *MakeRecord());
  Report(MakeRequestWillBeSent("3", "https://a.test/3"));
  EXPECT_TRUE(TakeEvents().empty());

  // The records from before do not exist after the handler is enabled again.
  Enable();
  auto response = MakeRendererResponse("https://a.test/");
  Report(MakeResponseReceived("1", std::move(response)));
  EXPECT_FALSE(TakeOneEvent().FindByDottedPath("params.response.protocol"));

  response = MakeRendererResponse("https://a.test/2");
  Report(MakeResponseReceived("2", std::move(response)));
  EXPECT_FALSE(TakeOneEvent().FindByDottedPath("params.response.protocol"));
}

// Two handlers on the same renderer process share its store. Disabling one
// keeps the store; disabling both drops it.
TEST_F(NetworkHandlerRendererReportTest, TwoHandlersOnSameProcessShareStore) {
  TestDevToolsClient client2;
  ASSERT_TRUE(agent_host().AttachClient(&client2));
  std::vector<NetworkHandler*> handlers = NetworkHandler::ForAgentHost(
      static_cast<DevToolsAgentHostImpl*>(&agent_host()));
  ASSERT_EQ(handlers.size(), 2u);
  NetworkHandler* handler2 =
      handlers[0] == &handler() ? handlers[1] : handlers[0];
  handler2->Enable(std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                   std::nullopt);

  AddRecord("1", "https://a.test/", *MakeRecord());
  Disable();

  // The second handler is still enabled, so the store keeps the record.
  handler2->RendererReportedNetworkEvent(
      MakeResponseReceived("1", MakeRendererResponse("https://a.test/")));
  bool found_protocol = false;
  for (const std::string& raw : client2.messages()) {
    std::optional<base::DictValue> message =
        base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
    if (message && message->FindString("method") &&
        *message->FindString("method") == "Network.responseReceived") {
      EXPECT_EQ("h2",
                *message->FindStringByDottedPath("params.response.protocol"));
      found_protocol = true;
    }
  }
  EXPECT_TRUE(found_protocol);

  // Disabling the second handler drops the store.
  handler2->Disable();
  EXPECT_TRUE(agent_host().DetachClient(&client2));

  Enable();
  Report(MakeResponseReceived("1", MakeRendererResponse("https://a.test/")));
  EXPECT_FALSE(TakeOneEvent().FindByDottedPath("params.response.protocol"));
}

// Moving a handler to another renderer process acquires the new process and
// releases the old process.
TEST_F(NetworkHandlerRendererReportTest, CrossProcessSetRendererMovesGate) {
  const ChildProcessId old_pid = main_test_rfh()->GetProcess()->GetID();
  AddRecord("old", "https://a.test/old", *MakeRecord());

  MockRenderProcessHost new_process(browser_context());
  const ChildProcessId new_pid = new_process.GetID();
  ASSERT_NE(old_pid, new_pid);

  handler().SetRenderer(new_pid.GetUnsafeValue(), nullptr);
  NetworkHandler::OnResponseRecordForTesting(
      new_pid, "new", GURL("https://a.test/new"), MakeRecord());
  Report(
      MakeResponseReceived("new", MakeRendererResponse("https://a.test/new")));
  EXPECT_EQ("h2",
            *TakeOneEvent().FindStringByDottedPath("params.response.protocol"));

  // Returning to the old process shows that its previous store was dropped.
  handler().SetRenderer(old_pid.GetUnsafeValue(), main_test_rfh());
  Report(
      MakeResponseReceived("old", MakeRendererResponse("https://a.test/old")));
  EXPECT_FALSE(TakeOneEvent().FindByDottedPath("params.response.protocol"));
}

// Destroying an enabled handler without calling Disable() releases its gate
// and drops the store.
TEST_F(NetworkHandlerRendererReportTest, DestroyEnabledHandlerReleasesGate) {
  AddRecord("1", "https://a.test/", *MakeRecord());
  Detach();

  TestDevToolsClient client2;
  ASSERT_TRUE(agent_host().AttachClient(&client2));
  std::vector<NetworkHandler*> handlers = NetworkHandler::ForAgentHost(
      static_cast<DevToolsAgentHostImpl*>(&agent_host()));
  ASSERT_EQ(handlers.size(), 1u);
  NetworkHandler* handler2 = handlers.front();
  handler2->Enable(std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                   std::nullopt);
  handler2->RendererReportedNetworkEvent(
      MakeResponseReceived("1", MakeRendererResponse("https://a.test/")));

  bool found_response = false;
  for (const std::string& raw : client2.messages()) {
    std::optional<base::DictValue> message =
        base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
    if (message && message->FindString("method") &&
        *message->FindString("method") == "Network.responseReceived") {
      EXPECT_FALSE(message->FindByDottedPath("params.response.protocol"));
      found_response = true;
    }
  }
  EXPECT_TRUE(found_response);
  EXPECT_TRUE(agent_host().DetachClient(&client2));
}

class NetworkHandlerRendererReportFeatureDisabledTest
    : public NetworkHandlerRendererReportTest {
 protected:
  NetworkHandlerRendererReportFeatureDisabledTest()
      : NetworkHandlerRendererReportTest(/*enable_feature=*/false) {}
};

// When kDevToolsNetworkEventsInBrowser is disabled, enabling NetworkHandler
// does not acquire a response record store.
TEST_F(NetworkHandlerRendererReportFeatureDisabledTest,
       FeatureDisabledDoesNotAcquireStore) {
  AddRecord("1", "https://a.test/", *MakeRecord());
  Report(MakeResponseReceived("1", MakeRendererResponse("https://a.test/")));
  base::DictValue event = TakeOneEvent();
  EXPECT_EQ("unknown",
            *event.FindStringByDottedPath("params.response.securityState"));
  EXPECT_FALSE(event.FindByDottedPath("params.response.protocol"));
}

// Exercises the real DevToolsResponseRecordSink pipe against the in-process
// NetworkService, including sink disconnect, OnNetworkServiceProcessGone(),
// ReconnectAndSendAll(), and Disable() cleanup.
TEST_F(NetworkHandlerRendererReportTest, NetworkServiceSinkAndReconnect) {
  const network::OriginatingProcessId pid =
      network::OriginatingProcessId::renderer(
          ToRendererProcessId(main_test_rfh()->GetProcess()->GetID()));

  auto send_record_from_network_service = [&](const std::string& request_id,
                                              const GURL& url) {
    auto* service = network::NetworkService::GetNetworkServiceForTesting();
    EXPECT_TRUE(service);
    return service && service->SendDevToolsResponseRecord(pid, request_id, url,
                                                          MakeRecord());
  };

  // Flush the initial SetDevToolsResponseRecordSink and
  // SetDevToolsResponseRecordsEnabled(true) calls to the NetworkService.
  FlushNetworkServiceInstanceForTesting();
  ASSERT_TRUE(send_record_from_network_service("1", GURL("https://a.test/1")));
  base::RunLoop().RunUntilIdle();

  Report(MakeResponseReceived("1", MakeRendererResponse("https://a.test/1")));
  EXPECT_EQ("h2",
            *TakeOneEvent().FindStringByDottedPath("params.response.protocol"));

  // Replace the sink on the NetworkService with an immediately-closed pipe to
  // trigger OnSinkDisconnected() and clear the enabled state in NetworkService.
  {
    mojo::PendingRemote<network::mojom::DevToolsResponseRecordSink> dummy_sink;
    std::ignore = dummy_sink.InitWithNewPipeAndPassReceiver();
    auto* service = network::NetworkService::GetNetworkServiceForTesting();
    ASSERT_TRUE(service);
    service->SetDevToolsResponseRecordSink(std::move(dummy_sink));
    service->SetDevToolsResponseRecordsEnabled(pid.renderer_process_id(),
                                               false);
  }
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(send_record_from_network_service("2", GURL("https://a.test/2")));

  // Simulate a network service crash: OnNetworkServiceProcessGone() posts
  // ReconnectAndSendAll(), which re-binds the sink and re-enables `pid`.
  NetworkHandler::OnNetworkServiceProcessGoneForTesting();
  base::RunLoop().RunUntilIdle();
  FlushNetworkServiceInstanceForTesting();

  ASSERT_TRUE(send_record_from_network_service("2", GURL("https://a.test/2")));
  base::RunLoop().RunUntilIdle();

  Report(MakeResponseReceived("2", MakeRendererResponse("https://a.test/2")));
  EXPECT_EQ("h2",
            *TakeOneEvent().FindStringByDottedPath("params.response.protocol"));

  // Disabling the last handler disables `pid` in the NetworkService.
  Disable();
  FlushNetworkServiceInstanceForTesting();
  EXPECT_FALSE(send_record_from_network_service("3", GURL("https://a.test/3")));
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

// A string of a report that is not UTF-8 must not break the CDP message.
TEST_F(NetworkHandlerRendererReportTest, SanitizesStringsOfReport) {
  auto response = MakeRendererResponse("http://a.test/");
  response->status_text = "caf\xe9";
  response->mime_type = "\xff";
  Report(MakeResponseReceived("id\xe9", std::move(response)));
  base::DictValue event = TakeOneEvent();
  EXPECT_EQ("id\xc3\xa9", *event.FindStringByDottedPath("params.requestId"));
  EXPECT_EQ("caf\xc3\xa9",
            *event.FindStringByDottedPath("params.response.statusText"));
  EXPECT_EQ("\xc3\xbf",
            *event.FindStringByDottedPath("params.response.mimeType"));
}

// Browser-recorded worker main script metadata is used when the report's
// request ID matches the handler's DevTools token.
TEST_F(NetworkHandlerRendererReportTest, WorkerMainScriptRecordMatchesToken) {
  const base::UnguessableToken token = main_test_rfh()->devtools_frame_token();
  auto head = network::mojom::URLResponseHead::New();
  head->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 8443);
  head->alpn_negotiated_protocol = "http/1.1";
  head->load_timing.socket_reused = true;
  head->load_timing.socket_log_id = 77;
  head->ssl_info = MakeRecord()->ssl_info;
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("https://a.test/worker.js"), *head);

  // Matching token gets the recorded connection and security metadata.
  Report(MakeResponseReceived(
      token.ToString(), MakeRendererResponse("https://a.test/worker.js")));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("secure", result->FindStr("securityState"));
  EXPECT_TRUE(result->FindDict("securityDetails"));
  EXPECT_EQ("1.2.3.4", result->FindStr("remoteIPAddress"));
  EXPECT_EQ(8443, result->FindInt("remotePort"));
  EXPECT_EQ("http/1.1", result->FindStr("protocol"));
  EXPECT_EQ(true, result->FindBool("connectionReused"));
  EXPECT_EQ(77.0, result->FindDouble("connectionId"));

  // A different request ID does not read another worker's main script record.
  const base::UnguessableToken other_token = base::UnguessableToken::Create();
  NetworkHandler::RecordWorkerMainScriptResponse(
      other_token, GURL("https://a.test/other.js"), *head);
  Report(MakeResponseReceived(other_token.ToString(),
                              MakeRendererResponse("https://a.test/other.js")));
  event = TakeOneEvent();
  result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("unknown", result->FindStr("securityState"));
  EXPECT_FALSE(result->contains("securityDetails"));
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("protocol"));
}

// Worker main script records survive Network.disable while a root
// DevToolsSession stays open, and are cleared when the last root session
// closes.
TEST_F(NetworkHandlerRendererReportTest,
       WorkerMainScriptRecordsAreClearedWithLastRootSession) {
  const base::UnguessableToken token = main_test_rfh()->devtools_frame_token();
  auto head = network::mojom::URLResponseHead::New();
  head->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 8443);
  head->alpn_negotiated_protocol = "http/1.1";
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("https://a.test/worker.js"), *head);

  // Disabling the handler while the root session stays attached keeps the
  // record so a worker target that enables Network later can still read it.
  handler().Disable();
  Enable();

  Report(MakeResponseReceived(
      token.ToString(), MakeRendererResponse("https://a.test/worker.js")));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("1.2.3.4", result->FindStr("remoteIPAddress"));
  EXPECT_EQ("http/1.1", result->FindStr("protocol"));

  // Detaching the last root session clears the worker main script records.
  Detach();
  TestDevToolsClient client2;
  ASSERT_TRUE(agent_host().AttachClient(&client2));
  std::vector<NetworkHandler*> handlers = NetworkHandler::ForAgentHost(
      static_cast<DevToolsAgentHostImpl*>(&agent_host()));
  ASSERT_EQ(handlers.size(), 1u);
  NetworkHandler* handler2 = handlers.front();
  handler2->Enable(std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                   std::nullopt);
  handler2->RendererReportedNetworkEvent(MakeResponseReceived(
      token.ToString(), MakeRendererResponse("https://a.test/worker.js")));

  bool found_response = false;
  for (const std::string& raw : client2.messages()) {
    std::optional<base::DictValue> message =
        base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
    if (message && message->FindString("method") &&
        *message->FindString("method") == "Network.responseReceived") {
      EXPECT_FALSE(
          message->FindByDottedPath("params.response.remoteIPAddress"));
      EXPECT_FALSE(message->FindByDottedPath("params.response.protocol"));
      found_response = true;
    }
  }
  EXPECT_TRUE(found_response);
  EXPECT_TRUE(agent_host().DetachClient(&client2));
}

// Per-process store records take precedence over worker main script records.
TEST_F(NetworkHandlerRendererReportTest,
       PerProcessRecordTakesPrecedenceOverWorkerMainScriptRecord) {
  const base::UnguessableToken token = main_test_rfh()->devtools_frame_token();
  auto head = network::mojom::URLResponseHead::New();
  head->remote_endpoint = net::IPEndPoint(net::IPAddress(9, 9, 9, 9), 8080);
  head->alpn_negotiated_protocol = "http/1.1";
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("https://a.test/worker.js"), *head);

  auto record = MakeRecord();
  AddRecord(token.ToString(), "https://a.test/worker.js", *record);

  Report(MakeResponseReceived(
      token.ToString(), MakeRendererResponse("https://a.test/worker.js")));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("h2", result->FindStr("protocol"));
  EXPECT_EQ("1.2.3.4", result->FindStr("remoteIPAddress"));
  EXPECT_EQ(443, result->FindInt("remotePort"));
}

// Service worker responses and non-HTTP(S) URLs are not recorded as trusted
// worker main script responses.
TEST_F(NetworkHandlerRendererReportTest,
       WorkerMainScriptRecordIgnoresServiceWorkerAndNonHttp) {
  const base::UnguessableToken token = main_test_rfh()->devtools_frame_token();
  auto sw_head = network::mojom::URLResponseHead::New();
  sw_head->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 443);
  sw_head->alpn_negotiated_protocol = "h2";
  sw_head->was_fetched_via_service_worker = true;
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("https://a.test/sw-worker.js"), *sw_head);

  Report(MakeResponseReceived(
      token.ToString(), MakeRendererResponse("https://a.test/sw-worker.js")));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("protocol"));

  auto blob_head = network::mojom::URLResponseHead::New();
  blob_head->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 443);
  blob_head->alpn_negotiated_protocol = "h2";
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("blob:https://a.test/123"), *blob_head);

  Report(MakeResponseReceived(token.ToString(),
                              MakeRendererResponse("blob:https://a.test/123")));
  event = TakeOneEvent();
  result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_EQ("blob", result->FindStr("protocol"));
}

// WorkletDevToolsAgentHost attaches a NetworkHandler that reads per-process
// response records and reports its parent frame ID for bfcache cleanup.
TEST_F(NetworkHandlerRendererReportTest,
       WorkletAgentHostAttachesNetworkHandler) {
  const std::string parent_frame_id =
      main_test_rfh()->GetDevToolsFrameToken().ToString();
  auto worklet_host = base::MakeRefCounted<WorkletDevToolsAgentHost>(
      main_test_rfh()->GetProcess()->GetID().GetUnsafeValue(),
      GURL("https://a.test/worklet.js"), "worklet",
      base::UnguessableToken::Create(), agent_host().GetId(), parent_frame_id,
      base::DoNothing());
  EXPECT_TRUE(static_cast<DevToolsAgentHostImpl*>(worklet_host.get())
                  ->GetParentFrameId()
                  .empty());
  EXPECT_EQ(parent_frame_id,
            static_cast<WorkerOrWorkletDevToolsAgentHost*>(worklet_host.get())
                ->GetParentFrameIdForPreservedNetworkConditions());
  TestDevToolsClient worklet_client;
  ASSERT_TRUE(worklet_host->AttachClient(&worklet_client));
  base::ScopedClosureRunner detach_worklet(base::BindOnce(
      [](scoped_refptr<WorkletDevToolsAgentHost> host,
         TestDevToolsClient* client) {
        EXPECT_TRUE(host->DetachClient(client));
      },
      worklet_host, &worklet_client));

  // Disable the main frame's NetworkHandler so this test verifies that the
  // worklet handler opens the per-process response record gate on its own.
  handler().Disable();

  std::vector<NetworkHandler*> handlers =
      NetworkHandler::ForAgentHost(worklet_host.get());
  ASSERT_EQ(handlers.size(), 1u);
  NetworkHandler* worklet_handler = handlers.front();
  worklet_handler->Enable(std::nullopt, std::nullopt, std::nullopt,
                          std::nullopt, std::nullopt);

  // EmulateNetworkConditions is rejected before applying conditions on
  // worklets.
  EXPECT_TRUE(worklet_handler
                  ->EmulateNetworkConditions(
                      /*offline=*/true, /*latency=*/0,
                      /*download_throughput=*/0, /*upload_throughput=*/0,
                      std::nullopt, std::nullopt, std::nullopt, std::nullopt)
                  .IsError());

  AddRecord("w1", "https://a.test/worklet.js", *MakeRecord());
  worklet_handler->RendererReportedNetworkEvent(MakeResponseReceived(
      "w1", MakeRendererResponse("https://a.test/worklet.js")));

  bool found_response = false;
  for (const std::string& raw : worklet_client.messages()) {
    std::optional<base::DictValue> message =
        base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
    if (message && message->FindStr("method") == "Network.responseReceived") {
      EXPECT_EQ("secure",
                message->FindStrByDottedPath("params.response.securityState"));
      EXPECT_EQ("h2", message->FindStrByDottedPath("params.response.protocol"));
      found_response = true;
    }
  }
  EXPECT_TRUE(found_response);
}

// RequestWillBeSent with a redirect_response uses the worker main script
// fallback store when the request ID matches the handler's DevTools token.
TEST_F(NetworkHandlerRendererReportTest,
       WorkerMainScriptRecordUsedForRedirectResponse) {
  const base::UnguessableToken token = main_test_rfh()->devtools_frame_token();
  auto head = network::mojom::URLResponseHead::New();
  head->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 8443);
  head->alpn_negotiated_protocol = "http/1.1";
  head->ssl_info = MakeRecord()->ssl_info;
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("https://a.test/redirect.js"), *head);

  auto redirect = MakeRendererResponse("https://a.test/redirect.js");
  redirect->status_code = 302;
  redirect->status_text = "Found";
  Report(MakeRequestWillBeSent(token.ToString(), "https://a.test/worker.js",
                               std::move(redirect)));

  base::DictValue event = TakeOneEvent();
  const base::DictValue* result =
      event.FindDictByDottedPath("params.redirectResponse");
  ASSERT_TRUE(result);
  EXPECT_EQ("secure", result->FindStr("securityState"));
  EXPECT_TRUE(result->FindDict("securityDetails"));
  EXPECT_EQ("1.2.3.4", result->FindStr("remoteIPAddress"));
  EXPECT_EQ(8443, result->FindInt("remotePort"));
  EXPECT_EQ("http/1.1", result->FindStr("protocol"));
}

// A memory cache hit (original_request_id set) skips the worker main script
// fallback store.
TEST_F(NetworkHandlerRendererReportTest,
       MemoryCacheHitSkipsWorkerMainScriptFallback) {
  const base::UnguessableToken token = main_test_rfh()->devtools_frame_token();
  auto head = network::mojom::URLResponseHead::New();
  head->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 8443);
  head->alpn_negotiated_protocol = "http/1.1";
  head->ssl_info = MakeRecord()->ssl_info;
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("https://a.test/worker.js"), *head);

  auto response = MakeRendererResponse("https://a.test/worker.js");
  response->original_request_id = "original-1";
  Report(MakeResponseReceived(token.ToString(), std::move(response)));

  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("unknown", result->FindStr("securityState"));
  EXPECT_FALSE(result->contains("securityDetails"));
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("protocol"));
}

// Records UMA outcomes for response record lookups, including late records
// that arrive after a renderer report already missed.
TEST_F(NetworkHandlerRendererReportTest, ResponseRecordLookupUma) {
  base::HistogramTester histograms;
  constexpr char kHistogram[] =
      "DevTools.NetworkEventsInBrowser.ResponseRecordLookup";

  // Hit: record arrives before the renderer report.
  AddRecord("1", "https://a.test/hit", *MakeRecord());
  Report(MakeResponseReceived("1", MakeRendererResponse("https://a.test/hit")));
  TakeOneEvent();

  // Miss followed by a late record: measures the cross-pipe race.
  Report(
      MakeResponseReceived("2", MakeRendererResponse("https://a.test/race")));
  TakeOneEvent();
  AddRecord("2", "https://a.test/race", *MakeRecord());

  // Miss with no record ever arriving (e.g. synthetic response).
  Report(MakeResponseReceived(
      "3", MakeRendererResponse("https://a.test/miss-only")));
  TakeOneEvent();

  // Non-HTTP(S) responses do not emit samples.
  Report(MakeResponseReceived("4", MakeRendererResponse("data:text/plain,hi")));
  TakeOneEvent();

  // Memory cache hits (original_request_id set) do not emit samples.
  auto cached_response = MakeRendererResponse("https://a.test/hit");
  cached_response->original_request_id = "1";
  Report(MakeResponseReceived("5", std::move(cached_response)));
  TakeOneEvent();

  // Browser-fetched worker main script fallback hits do not emit samples.
  const base::UnguessableToken token = main_test_rfh()->devtools_frame_token();
  auto head = network::mojom::URLResponseHead::New();
  head->remote_endpoint = net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 8443);
  head->alpn_negotiated_protocol = "http/1.1";
  NetworkHandler::RecordWorkerMainScriptResponse(
      token, GURL("https://a.test/worker.js"), *head);
  Report(MakeResponseReceived(
      token.ToString(), MakeRendererResponse("https://a.test/worker.js")));
  TakeOneEvent();

  // Service worker responses do not emit samples or record missed lookups
  // (even if a losing racing network load later delivers a record).
  auto sw_response = MakeRendererResponse("https://a.test/sw-handled");
  sw_response->service_worker_response_source =
      network::mojom::FetchResponseSource::kCacheStorage;
  Report(MakeResponseReceived("6", std::move(sw_response)));
  TakeOneEvent();
  AddRecord("6", "https://a.test/sw-handled", *MakeRecord());

  histograms.ExpectBucketCount(kHistogram,
                               DevToolsResponseRecordLookupOutcome::kHit, 1);
  histograms.ExpectBucketCount(kHistogram,
                               DevToolsResponseRecordLookupOutcome::kMiss, 2);
  histograms.ExpectBucketCount(
      kHistogram, DevToolsResponseRecordLookupOutcome::kLateRecordArrived, 1);
  histograms.ExpectTotalCount(kHistogram, 4);
}

// When a renderer process crashes, its DevToolsResponseStore is cleared
// immediately without waiting for target reload or detach, and the map entry is
// retained so subsequent loads after reuse still receive metadata.
TEST_F(NetworkHandlerRendererReportTest, RendererCrashClearsResponseStore) {
  AddRecord("1", "https://a.test/before-crash", *MakeRecord());
  main_test_rfh()->GetProcess()->SimulateCrash();
  // Drain any Inspector.targetCrashed notification emitted on crash.
  TakeEvents();

  Report(MakeResponseReceived(
      "1", MakeRendererResponse("https://a.test/before-crash")));
  {
    base::DictValue event = TakeOneEvent();
    EXPECT_FALSE(event.FindByDottedPath("params.response.protocol"));
  }

  // Subsequent records for the reused RenderProcessHost still populate
  // metadata.
  AddRecord("2", "https://a.test/after-crash", *MakeRecord());
  Report(MakeResponseReceived(
      "2", MakeRendererResponse("https://a.test/after-crash")));
  {
    base::DictValue event = TakeOneEvent();
    EXPECT_EQ("h2", event.FindStrByDottedPath("params.response.protocol"));
  }
}

// When a RenderProcessHost is destroyed while NetworkHandler is still enabled
// on it, RenderProcessHostDestroyed() erases its store, drops late records for
// that process ID, and lets a subsequent Release() clean up cleanly.
TEST_F(NetworkHandlerRendererReportTest,
       RendererProcessDestroyedErasesResponseStore) {
  const ChildProcessId old_pid = main_test_rfh()->GetProcess()->GetID();
  auto temp_process =
      std::make_unique<MockRenderProcessHost>(browser_context());
  const ChildProcessId temp_pid = temp_process->GetID();
  ASSERT_NE(old_pid, temp_pid);

  handler().SetRenderer(temp_pid.GetUnsafeValue(), nullptr);
  NetworkHandler::OnResponseRecordForTesting(
      temp_pid, "1", GURL("https://a.test/before-destroy"), MakeRecord());
  Report(MakeResponseReceived(
      "1", MakeRendererResponse("https://a.test/before-destroy")));
  {
    base::DictValue event = TakeOneEvent();
    EXPECT_EQ("h2", event.FindStrByDottedPath("params.response.protocol"));
  }

  // Destroying the process host triggers RenderProcessHostDestroyed().
  temp_process.reset();

  // Existing records are erased and late records for the destroyed process ID
  // are dropped.
  NetworkHandler::OnResponseRecordForTesting(
      temp_pid, "2", GURL("https://a.test/after-destroy"), MakeRecord());
  Report(MakeResponseReceived(
      "1", MakeRendererResponse("https://a.test/before-destroy")));
  {
    base::DictValue event = TakeOneEvent();
    EXPECT_FALSE(event.FindByDottedPath("params.response.protocol"));
  }
  Report(MakeResponseReceived(
      "2", MakeRendererResponse("https://a.test/after-destroy")));
  {
    base::DictValue event = TakeOneEvent();
    EXPECT_FALSE(event.FindByDottedPath("params.response.protocol"));
  }

  // Returning to the original process triggers Release() on the destroyed
  // process ID after its observation was already removed.
  handler().SetRenderer(old_pid.GetUnsafeValue(), main_test_rfh());
}

// When Fetch.continueRequest overrides a request URL in the browser process,
// the renderer still reports the original URL, and the handler resolves the
// response record via the recorded URL override alias.
TEST_F(NetworkHandlerRendererReportTest,
       FetchUrlOverrideMatchesOverriddenResponseRecord) {
  const GURL original_url("https://a.test/original");
  const GURL overridden_url("http://b.test:8000/modified");
  NetworkHandler::RecordUrlOverride(main_test_rfh()->GetProcess()->GetID(),
                                    "req-override", original_url,
                                    overridden_url);

  auto record = network::mojom::DevToolsResponseRecord::New();
  record->remote_endpoint = net::IPEndPoint(net::IPAddress(127, 0, 0, 1), 8000);
  record->http_version = net::HttpVersion(1, 1);
  AddRecord("req-override", overridden_url.spec(), *record);

  Report(MakeResponseReceived("req-override",
                              MakeRendererResponse(original_url.spec())));

  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ(original_url.spec(), result->FindStr("url"));
  EXPECT_EQ("unknown", result->FindStr("securityState"));
  EXPECT_FALSE(result->contains("securityDetails"));
  EXPECT_EQ("127.0.0.1", result->FindStr("remoteIPAddress"));
  EXPECT_EQ(8000, result->FindInt("remotePort"));
  EXPECT_EQ("http/1.1", result->FindStr("protocol"));

  // Reverse cross-scheme override (http:// -> https:// with ssl_info): keeps
  // connection metadata from the overridden load, computes securityState from
  // the reported non-cryptographic URL, and omits securityDetails to match
  // Blink's SetSecurityStyleAndDetails().
  const GURL http_original_url("http://127.0.0.1/original");
  const GURL https_overridden_url("https://b.test/modified");
  NetworkHandler::RecordUrlOverride(main_test_rfh()->GetProcess()->GetID(),
                                    "req-override-http-to-https",
                                    http_original_url, https_overridden_url);
  AddRecord("req-override-http-to-https", https_overridden_url.spec(),
            *MakeRecord());
  Report(MakeResponseReceived("req-override-http-to-https",
                              MakeRendererResponse(http_original_url.spec())));

  base::DictValue reverse_event = TakeOneEvent();
  const base::DictValue* reverse_result =
      reverse_event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(reverse_result);
  EXPECT_EQ(http_original_url.spec(), reverse_result->FindStr("url"));
  EXPECT_EQ("secure", reverse_result->FindStr("securityState"));
  EXPECT_FALSE(reverse_result->contains("securityDetails"));
  EXPECT_EQ("1.2.3.4", reverse_result->FindStr("remoteIPAddress"));
  EXPECT_EQ(443, reverse_result->FindInt("remotePort"));
  EXPECT_EQ("h2", reverse_result->FindStr("protocol"));
}

// NetworkHandler::RecordResponseHead() populates the per-process store under
// the renderer's request ID so updated service worker main scripts inherit
// trusted connection and security metadata.
TEST_F(NetworkHandlerRendererReportTest,
       RecordResponseHeadPopulatesPerProcessStore) {
  const GURL url("https://a.test/sw.js");
  auto response_head = network::mojom::URLResponseHead::New();
  response_head->remote_endpoint =
      net::IPEndPoint(net::IPAddress(1, 2, 3, 4), 443);
  response_head->alpn_negotiated_protocol = "h2";
  response_head->was_fetched_via_spdy = true;
  response_head->load_timing.socket_reused = true;
  response_head->load_timing.socket_log_id = 77;
  net::SSLInfo ssl_info;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_3,
                                     &ssl_info.connection_status);
  response_head->ssl_info = ssl_info;

  NetworkHandler::RecordResponseHead(main_test_rfh()->GetProcess()->GetID(),
                                     "1234.5", url, *response_head);

  Report(MakeResponseReceived("1234.5", MakeRendererResponse(url.spec())));

  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("secure", result->FindStr("securityState"));
  EXPECT_TRUE(result->FindDict("securityDetails"));
  EXPECT_EQ("1.2.3.4", result->FindStr("remoteIPAddress"));
  EXPECT_EQ(443, result->FindInt("remotePort"));
  EXPECT_EQ("h2", result->FindStr("protocol"));
  EXPECT_EQ(true, result->FindBool("connectionReused"));
  EXPECT_EQ(77.0, result->FindDouble("connectionId"));

  // Guard clauses: non-HTTP(S) URLs and responses fetched via a service worker
  // are not stored.
  const GURL extension_url("chrome-extension://abcdef/sw.js");
  NetworkHandler::RecordResponseHead(main_test_rfh()->GetProcess()->GetID(),
                                     "1234.6", extension_url, *response_head);
  Report(MakeResponseReceived("1234.6",
                              MakeRendererResponse(extension_url.spec())));
  base::DictValue non_http_event = TakeOneEvent();
  const base::DictValue* non_http_result =
      non_http_event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(non_http_result);
  EXPECT_FALSE(non_http_result->contains("remoteIPAddress"));
  EXPECT_FALSE(non_http_result->contains("securityDetails"));
  EXPECT_EQ("chrome-extension", non_http_result->FindStr("protocol"));

  auto sw_response_head = response_head.Clone();
  sw_response_head->was_fetched_via_service_worker = true;
  const GURL sw_url("https://a.test/from-sw.js");
  NetworkHandler::RecordResponseHead(main_test_rfh()->GetProcess()->GetID(),
                                     "1234.7", sw_url, *sw_response_head);
  Report(MakeResponseReceived("1234.7", MakeRendererResponse(sw_url.spec())));
  base::DictValue sw_event = TakeOneEvent();
  const base::DictValue* sw_result =
      sw_event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(sw_result);
  EXPECT_FALSE(sw_result->contains("remoteIPAddress"));
  EXPECT_FALSE(sw_result->contains("protocol"));
}

// Removing a response record (as Fetch.fulfillRequest does at the response
// stage) prevents the synthetic response from inheriting the replaced load's
// connection and security metadata.
TEST_F(NetworkHandlerRendererReportTest,
       RemoveResponseRecordDropsReplacedNetworkMetadata) {
  const GURL url("https://a.test/fulfilled");
  AddRecord("req-fulfill", url.spec(), *MakeRecord());
  NetworkHandler::RemoveResponseRecord(main_test_rfh()->GetProcess()->GetID(),
                                       "req-fulfill", url);

  Report(MakeResponseReceived("req-fulfill", MakeRendererResponse(url.spec())));
  base::DictValue event = TakeOneEvent();
  const base::DictValue* result = event.FindDictByDottedPath("params.response");
  ASSERT_TRUE(result);
  EXPECT_EQ("unknown", result->FindStr("securityState"));
  EXPECT_FALSE(result->contains("securityDetails"));
  EXPECT_FALSE(result->contains("remoteIPAddress"));
  EXPECT_FALSE(result->contains("remotePort"));
  EXPECT_FALSE(result->contains("protocol"));
}

// In a service worker static routing race, fetch-event and cache winners skip
// response record lookup so they do not inherit a losing network load's
// metadata, while a network winner still uses its record.
TEST_F(NetworkHandlerRendererReportTest,
       ServiceWorkerStaticRoutingRaceSkipsLookupWhenNonNetworkWins) {
  const GURL url("https://a.test/sw-race");
  AddRecord("req-race", url.spec(), *MakeRecord());

  auto make_routed_response =
      [&](network::mojom::ServiceWorkerRouterSourceType actual_source) {
        auto response = MakeRendererResponse(url.spec());
        response->service_worker_response_source =
            network::mojom::FetchResponseSource::kUnspecified;
        response->service_worker_router_info =
            network::mojom::ServiceWorkerRouterInfo::New();
        response->service_worker_router_info->matched_source_type = network::
            mojom::ServiceWorkerRouterSourceType::kRaceNetworkAndFetchEvent;
        response->service_worker_router_info->actual_source_type =
            actual_source;
        return response;
      };

  // Fetch handler wins: skips the losing network record.
  Report(MakeResponseReceived(
      "req-race",
      make_routed_response(
          network::mojom::ServiceWorkerRouterSourceType::kFetchEvent)));
  {
    base::DictValue event = TakeOneEvent();
    const base::DictValue* result =
        event.FindDictByDottedPath("params.response");
    ASSERT_TRUE(result);
    EXPECT_EQ("unknown", result->FindStr("securityState"));
    EXPECT_FALSE(result->contains("securityDetails"));
    EXPECT_FALSE(result->contains("remoteIPAddress"));
    EXPECT_FALSE(result->contains("protocol"));
  }

  // Cache wins: skips the losing network record.
  Report(MakeResponseReceived(
      "req-race", make_routed_response(
                      network::mojom::ServiceWorkerRouterSourceType::kCache)));
  {
    base::DictValue event = TakeOneEvent();
    const base::DictValue* result =
        event.FindDictByDottedPath("params.response");
    ASSERT_TRUE(result);
    EXPECT_EQ("unknown", result->FindStr("securityState"));
    EXPECT_FALSE(result->contains("securityDetails"));
    EXPECT_FALSE(result->contains("remoteIPAddress"));
    EXPECT_FALSE(result->contains("protocol"));
  }

  // Network wins: keeps full connection and security metadata from the record.
  Report(MakeResponseReceived(
      "req-race",
      make_routed_response(
          network::mojom::ServiceWorkerRouterSourceType::kNetwork)));
  {
    base::DictValue event = TakeOneEvent();
    const base::DictValue* result =
        event.FindDictByDottedPath("params.response");
    ASSERT_TRUE(result);
    EXPECT_EQ("secure", result->FindStr("securityState"));
    EXPECT_TRUE(result->FindDict("securityDetails"));
    EXPECT_EQ("1.2.3.4", result->FindStr("remoteIPAddress"));
    EXPECT_EQ(443, result->FindInt("remotePort"));
    EXPECT_EQ("h2", result->FindStr("protocol"));
  }
}

}  // namespace
}  // namespace content::protocol
