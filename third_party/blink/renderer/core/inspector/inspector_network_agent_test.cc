// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/inspector_network_agent.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "components/subresource_filter/core/common/first_party_origin.h"
#include "components/subresource_filter/core/common/memory_mapped_ruleset.h"
#include "components/subresource_filter/core/common/scoped_rule.h"
#include "components/subresource_filter/core/common/test_ruleset_creator.h"
#include "components/subresource_filter/core/common/test_ruleset_utils.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/cors/cors_error_status.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/cors.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/devtools/devtools_agent.mojom-blink.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom-blink.h"
#include "third_party/blink/public/platform/resource_request_blocked_reason.h"
#include "third_party/blink/renderer/core/core_probe_sink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/devtools_agent.h"
#include "third_party/blink/renderer/core/inspector/devtools_session.h"
#include "third_party/blink/renderer/core/inspector/identifiers_factory.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/inspector_task_runner.h"
#include "third_party/blink/renderer/core/inspector/main_thread_debugger.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/resource/css_style_sheet_resource.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_info.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/loader/fetch/raw_resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_error.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_request.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/loader/testing/mock_resource.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/text_encoding.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/inspector_protocol/crdtp/cbor.h"
#include "third_party/inspector_protocol/crdtp/json.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wshorten-64-to-32"
// third_party/flatbuffers/ included by indexed_ruleset.h is not ready for
// -Wshorten-64-to-32.
#include "components/subresource_filter/core/common/indexed_ruleset.h"
#pragma clang diagnostic pop

namespace blink {

namespace {

class NoopDevToolsAgentHost final : public mojom::blink::DevToolsAgentHost {
 public:
  void ChildTargetCreated(
      mojo::PendingRemote<mojom::blink::DevToolsAgent>,
      mojo::PendingReceiver<mojom::blink::DevToolsAgentHost>,
      const KURL&,
      const String&,
      const DevToolsWorkerToken&,
      bool,
      mojom::blink::DevToolsExecutionContextType) override {}
  void MainThreadDebuggerPaused() override {}
  void MainThreadDebuggerResumed() override {}
  void BringToForeground() override {}
};

struct RecordedHostCall {
  enum class Kind {
    kProtocolNotification,
    kNetworkEvent,
  };
  Kind kind;
  String notification_json;
  mojom::blink::RendererOriginatingSessionStatePtr session_state_updates;
  mojom::blink::DevToolsNetworkEventPtr network_event;
};

class RecordingDevToolsSessionHost final
    : public mojom::blink::DevToolsSessionHost {
 public:
  void DispatchProtocolResponse(
      mojom::blink::DevToolsMessagePtr,
      int32_t,
      mojom::blink::RendererOriginatingSessionStatePtr) override {}

  void DispatchProtocolNotification(
      mojom::blink::DevToolsMessagePtr message,
      mojom::blink::RendererOriginatingSessionStatePtr updates) override {
    RecordedHostCall call;
    call.kind = RecordedHostCall::Kind::kProtocolNotification;
    call.notification_json =
        String::FromUtf8(base::span<const uint8_t>(message->data));
    call.session_state_updates = std::move(updates);
    calls_.push_back(std::move(call));
  }

  void ReportNetworkEvent(
      mojom::blink::DevToolsNetworkEventPtr event) override {
    RecordedHostCall call;
    call.kind = RecordedHostCall::Kind::kNetworkEvent;
    call.network_event = std::move(event);
    calls_.push_back(std::move(call));
  }

  const Vector<RecordedHostCall>& Calls() const { return calls_; }
  void ClearCalls() { calls_.clear(); }

 private:
  Vector<RecordedHostCall> calls_;
};

class FakeProtocolSerializable final : public protocol::Serializable {
 public:
  explicit FakeProtocolSerializable(std::string json)
      : json_(std::move(json)) {}

  void AppendSerialized(std::vector<uint8_t>* out) const override {
    crdtp::Status status =
        crdtp::json::ConvertJSONToCBOR(crdtp::SpanFrom(json_), out);
    CHECK(status.ok()) << status.ToASCIIString();
  }

 private:
  std::string json_;
};

class NetworkSessionDevToolsAgentClient final
    : public GarbageCollected<NetworkSessionDevToolsAgentClient>,
      public DevToolsAgent::Client {
 public:
  explicit NetworkSessionDevToolsAgentClient(LocalFrame* frame)
      : frame_(frame) {}

  void Trace(Visitor* visitor) const override {
    visitor->Trace(frame_);
    visitor->Trace(session_);
    visitor->Trace(network_agent_);
    DevToolsAgent::Client::Trace(visitor);
  }

  void AttachSession(DevToolsSession* session, bool restore) override {
    session_ = session;
    v8::Isolate* isolate =
        frame_->GetPage()->GetAgentGroupScheduler().Isolate();
    MainThreadDebugger* debugger = MainThreadDebugger::Instance(isolate);
    session->ConnectToV8(debugger->GetV8Inspector(),
                         debugger->ContextGroupId(frame_));
    auto* inspected_frames = MakeGarbageCollected<InspectedFrames>(frame_);
    // DevToolsSession::Append() automatically wires DevToolsSession* on the
    // agent via InspectorAgent::SetDevToolsSession().
    network_agent_ = session->CreateAndAppend<InspectorNetworkAgent>(
        inspected_frames, nullptr, /*client_is_trusted=*/true);
  }

  void DetachSession(DevToolsSession*) override {
    network_agent_ = nullptr;
    session_ = nullptr;
  }

  void InspectElement(const gfx::Point&) override {}
  void DebuggerTaskStarted() override {}
  void DebuggerTaskFinished() override {}

  DevToolsSession* session() const { return session_.Get(); }
  InspectorNetworkAgent* network_agent() const { return network_agent_.Get(); }

 private:
  Member<LocalFrame> frame_;
  Member<DevToolsSession> session_;
  Member<InspectorNetworkAgent> network_agent_;
};

}  // namespace

class InspectorNetworkAgentTest : public PageTestBase {
 public:
  InspectorNetworkAgentTest() {
    feature_list_.InitAndEnableFeature(
        network::features::kDevToolsNetworkEventsInBrowser);
  }

  void SetUp() override {
    PageTestBase::SetUp();
    LocalFrame* frame = GetDocument().GetFrame();
    inspector_task_runner_ = InspectorTaskRunner::Create(
        frame->GetTaskRunner(TaskType::kInternalInspector));
    agent_client_ =
        MakeGarbageCollected<NetworkSessionDevToolsAgentClient>(frame);
    devtools_agent_ = MakeGarbageCollected<DevToolsAgent>(
        agent_client_, MakeGarbageCollected<InspectedFrames>(frame),
        frame->GetProbeSink(), inspector_task_runner_,
        frame->GetTaskRunner(TaskType::kInternalInspector));

    devtools_agent_->BindReceiver(
        agent_host_receiver_.BindNewEndpointAndPassDedicatedRemote(),
        agent_remote_.BindNewEndpointAndPassDedicatedReceiver(),
        frame->GetTaskRunner(TaskType::kInternalInspector));

    auto reattach_state = mojom::blink::DevToolsSessionState::New();
    reattach_state->browser_originating_session_state =
        mojom::blink::BrowserOriginatingSessionState::New();
    static_cast<mojom::blink::DevToolsAgent*>(devtools_agent_.Get())
        ->AttachDevToolsSession(
            session_host_receiver_.BindNewEndpointAndPassDedicatedRemote(),
            session_remote_.BindNewEndpointAndPassDedicatedReceiver(),
            io_session_remote_.InitWithNewPipeAndPassReceiver(),
            std::move(reattach_state),
            /*client_expects_binary_responses=*/false,
            /*client_is_trusted=*/true,
            /*session_id=*/String(),
            /*session_waits_for_debugger=*/false);
    test::RunPendingTasks();

    ASSERT_TRUE(session());
    ASSERT_TRUE(network_agent());
    network_agent()->enable(std::nullopt, std::nullopt, std::nullopt,
                            std::nullopt, std::nullopt);
    FlushAndPump();
    session_host_.ClearCalls();
  }

  void TearDown() override {
    if (devtools_agent_) {
      devtools_agent_->Dispose();
      devtools_agent_ = nullptr;
    }
    if (inspector_task_runner_) {
      inspector_task_runner_->Dispose();
      inspector_task_runner_ = nullptr;
    }
    test::RunPendingTasks();
    PageTestBase::TearDown();
  }

  void FlushAndPump() {
    if (devtools_agent_) {
      devtools_agent_->FlushProtocolNotifications();
    }
    test::RunPendingTasks();
  }

  DevToolsSession* session() const { return agent_client_->session(); }
  InspectorNetworkAgent* network_agent() const {
    return agent_client_->network_agent();
  }
  DocumentLoader* document_loader() {
    return GetDocument().GetFrame()->Loader().GetDocumentLoader();
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  NoopDevToolsAgentHost agent_host_;
  mojo::AssociatedReceiver<mojom::blink::DevToolsAgentHost>
      agent_host_receiver_{&agent_host_};
  mojo::AssociatedRemote<mojom::blink::DevToolsAgent> agent_remote_;
  RecordingDevToolsSessionHost session_host_;
  mojo::AssociatedReceiver<mojom::blink::DevToolsSessionHost>
      session_host_receiver_{&session_host_};
  mojo::AssociatedRemote<mojom::blink::DevToolsSession> session_remote_;
  mojo::PendingRemote<mojom::blink::DevToolsSession> io_session_remote_;
  scoped_refptr<InspectorTaskRunner> inspector_task_runner_;
  Persistent<NetworkSessionDevToolsAgentClient> agent_client_;
  Persistent<DevToolsAgent> devtools_agent_;
};

TEST_F(InspectorNetworkAgentTest, FifoInterleavingAndDetachedHandling) {
  static_cast<protocol::FrontendChannel*>(session())->SendProtocolNotification(
      std::make_unique<FakeProtocolSerializable>(R"({"method":"Test.first"})"));
  network_agent()->DidChangeResourcePriority(document_loader(), 101,
                                             ResourceLoadPriority::kHigh);
  static_cast<protocol::FrontendChannel*>(session())->SendProtocolNotification(
      std::make_unique<FakeProtocolSerializable>(
          R"({"method":"Test.second"})"));
  network_agent()->DidChangeResourcePriority(document_loader(), 102,
                                             ResourceLoadPriority::kLow);

  FlushAndPump();

  ASSERT_EQ(session_host_.Calls().size(), 4u);
  EXPECT_EQ(session_host_.Calls()[0].kind,
            RecordedHostCall::Kind::kProtocolNotification);
  EXPECT_NE(
      session_host_.Calls()[0].notification_json.Utf8().find("Test.first"),
      std::string::npos);

  EXPECT_EQ(session_host_.Calls()[1].kind,
            RecordedHostCall::Kind::kNetworkEvent);
  ASSERT_TRUE(session_host_.Calls()[1].network_event->is_priority_changed());
  EXPECT_EQ(session_host_.Calls()[1]
                .network_event->get_priority_changed()
                ->request_id,
            IdentifiersFactory::SubresourceRequestId(101));

  EXPECT_EQ(session_host_.Calls()[2].kind,
            RecordedHostCall::Kind::kProtocolNotification);
  EXPECT_NE(
      session_host_.Calls()[2].notification_json.Utf8().find("Test.second"),
      std::string::npos);

  EXPECT_EQ(session_host_.Calls()[3].kind,
            RecordedHostCall::Kind::kNetworkEvent);
  ASSERT_TRUE(session_host_.Calls()[3].network_event->is_priority_changed());
  EXPECT_EQ(session_host_.Calls()[3]
                .network_event->get_priority_changed()
                ->request_id,
            IdentifiersFactory::SubresourceRequestId(102));

  // Flushing only network events does not dispatch a protocol notification or
  // touch session state.
  session_host_.ClearCalls();
  network_agent()->DidChangeResourcePriority(document_loader(), 103,
                                             ResourceLoadPriority::kMedium);
  FlushAndPump();
  ASSERT_EQ(session_host_.Calls().size(), 1u);
  EXPECT_EQ(session_host_.Calls()[0].kind,
            RecordedHostCall::Kind::kNetworkEvent);

  // Sending a network event after Detach() is a safe no-op.
  DevToolsSession* detached_session = session();
  session_host_.ClearCalls();
  devtools_agent_->Dispose();
  devtools_agent_ = nullptr;
  ASSERT_EQ(session(), nullptr);
  auto event = mojom::blink::DevToolsRendererPriorityChanged::New();
  event->request_id = "detached-1";
  detached_session->SendNetworkEvent(
      mojom::blink::DevToolsNetworkEvent::NewPriorityChanged(std::move(event)));
  test::RunPendingTasks();
  EXPECT_TRUE(session_host_.Calls().empty());
}

TEST_F(InspectorNetworkAgentTest,
       ConversionRequestBlockedEmitsLoadingFinished) {
  ResourceRequest request(KURL("https://example.com/.well-known/register"));
  request.SetInspectorId(201);
  request.SetReferrerString(Referrer::NoReferrer());
  request.SetPriority(ResourceLoadPriority::kMedium);
  ResourceLoaderOptions options(/*world=*/nullptr);

  network_agent()->DidBlockRequest(
      request, document_loader(), KURL("https://example.com/"), options,
      ResourceRequestBlockedReason::kConversionRequest, ResourceType::kImage);
  FlushAndPump();

  ASSERT_EQ(session_host_.Calls().size(), 2u);
  ASSERT_EQ(session_host_.Calls()[0].kind,
            RecordedHostCall::Kind::kNetworkEvent);
  EXPECT_TRUE(
      session_host_.Calls()[0].network_event->is_request_will_be_sent());

  ASSERT_EQ(session_host_.Calls()[1].kind,
            RecordedHostCall::Kind::kNetworkEvent);
  ASSERT_TRUE(session_host_.Calls()[1].network_event->is_loading_finished());
  EXPECT_EQ(session_host_.Calls()[1]
                .network_event->get_loading_finished()
                ->request_id,
            IdentifiersFactory::SubresourceRequestId(201));
}

TEST_F(InspectorNetworkAgentTest,
       TrustTokenCacheHitEmitsServedFromCacheAndLoadingFinished) {
  ResourceError error(
      net::ERR_TRUST_TOKEN_OPERATION_SUCCESS_WITHOUT_SENDING_REQUEST,
      KURL("https://example.com/redeem"), std::nullopt);
  ASSERT_TRUE(error.IsTrustTokenCacheHit());

  network_agent()->DidFailLoading(GetDocument().GetFrame()->GetProbeSink(), 202,
                                  document_loader(), error,
                                  base::UnguessableToken::Create());
  FlushAndPump();

  ASSERT_EQ(session_host_.Calls().size(), 2u);
  ASSERT_TRUE(
      session_host_.Calls()[0].network_event->is_request_served_from_cache());
  EXPECT_EQ(session_host_.Calls()[0]
                .network_event->get_request_served_from_cache()
                ->request_id,
            IdentifiersFactory::SubresourceRequestId(202));

  ASSERT_TRUE(session_host_.Calls()[1].network_event->is_loading_finished());
  EXPECT_EQ(session_host_.Calls()[1]
                .network_event->get_loading_finished()
                ->request_id,
            IdentifiersFactory::SubresourceRequestId(202));
}

TEST_F(InspectorNetworkAgentTest,
       WillSendRequestReportsAdProvenanceAndContentUserAgent) {
  subresource_filter::testing::TestRulesetPair test_ruleset_pair;
  subresource_filter::testing::TestRulesetCreator ruleset_creator;
  ruleset_creator.CreateRulesetWithRules(
      {subresource_filter::testing::CreateSuffixRule("ad_script.js")},
      &test_ruleset_pair);
  scoped_refptr<const subresource_filter::MemoryMappedRuleset> ruleset =
      subresource_filter::MemoryMappedRuleset::CreateAndInitialize(
          subresource_filter::testing::TestRuleset::Open(
              test_ruleset_pair.indexed));
  subresource_filter::IndexedRulesetMatcher matcher(ruleset->data());
  const url_pattern_index::flat::UrlRule* rule = matcher.MatchedUrlRule(
      GURL(KURL("https://ads.example.com/ad_script.js")),
      subresource_filter::FirstPartyOrigin(
          SecurityOrigin::Create(KURL("https://example.com/"))->ToUrlOrigin()),
      url_pattern_index::proto::ELEMENT_TYPE_SCRIPT,
      /*disable_generic_rules=*/false);
  ASSERT_NE(rule, nullptr);

  ResourceRequest request(KURL("https://ads.example.com/ad_script.js"));
  request.SetInspectorId(203);
  request.SetReferrerString(Referrer::NoReferrer());
  request.SetPriority(ResourceLoadPriority::kMedium);
  request.SetContentUserAgent(AtomicString("CustomTestUA/1.0"));
  request.SetIsAdResource(subresource_filter::ScopedRule(ruleset, rule));

  ResourceLoaderOptions options(/*world=*/nullptr);
  FetchInitiatorInfo initiator_info;
  network_agent()->WillSendRequest(
      GetDocument().GetExecutionContext(), document_loader(),
      KURL("https://example.com/"), request, ResourceResponse(), options,
      ResourceType::kScript, RenderBlockingBehavior::kNonBlocking,
      base::TimeTicks::Now());
  FlushAndPump();

  ASSERT_EQ(session_host_.Calls().size(), 1u);
  ASSERT_TRUE(
      session_host_.Calls()[0].network_event->is_request_will_be_sent());
  const auto& report =
      session_host_.Calls()[0].network_event->get_request_will_be_sent();
  ASSERT_TRUE(report->request);
  EXPECT_TRUE(report->request->is_ad_related);
  ASSERT_TRUE(report->request->ad_provenance);
  EXPECT_FALSE(report->request->ad_provenance->filterlist_rule.IsNull());
  EXPECT_FALSE(report->request->ad_provenance->filterlist_rule.empty());

  bool found_ua = false;
  for (const auto& header : report->request->headers) {
    if (header->key == "User-Agent") {
      EXPECT_EQ(header->value, "CustomTestUA/1.0");
      found_ua = true;
    }
  }
  EXPECT_TRUE(found_ua);
}

TEST_F(InspectorNetworkAgentTest, StreamResourceContentEmitsBigBufferChunks) {
  ResourceRequest request(KURL("https://example.com/stream.txt"));
  request.SetInspectorId(204);
  request.SetReferrerString(Referrer::NoReferrer());
  request.SetPriority(ResourceLoadPriority::kMedium);
  ResourceLoaderOptions options(/*world=*/nullptr);

  network_agent()->WillSendRequest(
      GetDocument().GetExecutionContext(), document_loader(),
      KURL("https://example.com/"), request, ResourceResponse(), options,
      ResourceType::kRaw, RenderBlockingBehavior::kNonBlocking,
      base::TimeTicks::Now());

  ResourceResponse response(KURL("https://example.com/stream.txt"));
  response.SetHttpStatusCode(200);
  response.SetMimeType(AtomicString("text/plain"));
  network_agent()->DidReceiveResourceResponse(204, document_loader(), response,
                                              /*cached_resource=*/nullptr);
  FlushAndPump();
  session_host_.ClearCalls();

  String request_id = IdentifiersFactory::SubresourceRequestId(204);
  protocol::Binary buffered_data;
  protocol::Response stream_response =
      network_agent()->streamResourceContent(request_id, &buffered_data);
  ASSERT_TRUE(stream_response.IsSuccess());

  const std::string_view kChunk = "hello chunk";
  network_agent()->DidReceiveData(
      204, document_loader(), base::SpanOrSize<const char>(base::span(kChunk)));
  FlushAndPump();

  ASSERT_EQ(session_host_.Calls().size(), 1u);
  ASSERT_TRUE(session_host_.Calls()[0].network_event->is_data_received());
  const auto& report =
      session_host_.Calls()[0].network_event->get_data_received();
  EXPECT_EQ(report->request_id, request_id);
  EXPECT_EQ(report->data_length, static_cast<int>(kChunk.size()));
  ASSERT_TRUE(report->data.has_value());
  EXPECT_EQ(base::as_string_view(report->data->byte_span()), kChunk);
}

TEST_F(InspectorNetworkAgentTest,
       NotModifiedFallbackAndEmptyResponseSuppression) {
  // 304 response with empty MIME type and charset falls back to cached
  // resource's MIME type and charset.
  KURL url("https://example.com/app.js");
  auto* cached_resource = MakeGarbageCollected<MockResource>(url);
  ResourceResponse cached_response(url);
  cached_response.SetHttpStatusCode(200);
  cached_response.SetMimeType(AtomicString("text/javascript"));
  cached_response.SetTextEncodingName(AtomicString("utf-8"));
  cached_resource->SetResponse(cached_response);

  ResourceResponse not_modified(url);
  not_modified.SetHttpStatusCode(304);
  network_agent()->DidReceiveResourceResponse(205, document_loader(),
                                              not_modified, cached_resource);
  FlushAndPump();

  ASSERT_EQ(session_host_.Calls().size(), 1u);
  ASSERT_TRUE(session_host_.Calls()[0].network_event->is_response_received());
  const auto& report =
      session_host_.Calls()[0].network_event->get_response_received();
  ASSERT_TRUE(report->response);
  EXPECT_EQ(report->response->status_code, 304);
  EXPECT_EQ(report->response->mime_type, "text/javascript");
  EXPECT_EQ(report->response->charset, "utf-8");

  // An empty response (status 0, empty MIME type, no headers) suppresses
  // ResponseReceived.
  session_host_.ClearCalls();
  ResourceResponse empty_response(url);
  network_agent()->DidReceiveResourceResponse(206, document_loader(),
                                              empty_response,
                                              /*cached_resource=*/nullptr);
  FlushAndPump();
  EXPECT_TRUE(session_host_.Calls().empty());
}

TEST_F(InspectorNetworkAgentTest,
       NonUtf8CorsFailedParameterUsesLatin1Fallback) {
  network::CorsErrorStatus cors_status(
      network::mojom::CorsError::kWildcardOriginNotAllowed, "\xff\xfe");
  ResourceError error(KURL("https://example.com/cors"), cors_status);

  network_agent()->DidFailLoading(GetDocument().GetFrame()->GetProbeSink(), 207,
                                  document_loader(), error,
                                  base::UnguessableToken::Create());
  FlushAndPump();

  ASSERT_EQ(session_host_.Calls().size(), 1u);
  ASSERT_TRUE(session_host_.Calls()[0].network_event->is_loading_failed());
  const auto& report =
      session_host_.Calls()[0].network_event->get_loading_failed();
  ASSERT_TRUE(report->cors_error);
  EXPECT_EQ(report->cors_error->error,
            network::mojom::CorsError::kWildcardOriginNotAllowed);
  EXPECT_FALSE(report->cors_error->failed_parameter.IsNull());
  EXPECT_EQ(report->cors_error->failed_parameter,
            String::FromUtf8(base::byte_span_from_cstring("\xc3\xbf\xc3\xbe")));
}

TEST_F(InspectorNetworkAgentTest, FetchResourceContentFallsBackToMemoryCache) {
  ScopedMemoryCacheForTesting scoped_memory_cache(
      MakeGarbageCollected<MemoryCache>(
          base::MakeRefCounted<scheduler::FakeTaskRunner>()));

  const KURL url("https://example.com/cached.css");
  url_test_helpers::RegisterMockedErrorURLLoad(url);

  // Populate the document fetcher's per-URL map with a non-buffered RawResource
  // so the first lookup in FetchResourceContent() fails try_cached_resource.
  ResourceRequest raw_request(url);
  raw_request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  ResourceLoaderOptions raw_options(/*world_for_csp=*/nullptr);
  raw_options.data_buffering_policy = kDoNotBufferData;
  FetchParameters raw_params(std::move(raw_request), raw_options);
  Resource* raw_resource =
      RawResource::Fetch(raw_params, GetDocument().Fetcher(), nullptr);
  ASSERT_TRUE(raw_resource);
  ASSERT_EQ(GetDocument().Fetcher()->CachedResource(url), raw_resource);

  // Place a loaded CSSStyleSheetResource for the same URL in MemoryCache.
  CSSStyleSheetResource* css_resource =
      CSSStyleSheetResource::CreateForTest(url, Utf8Encoding());
  ResourceResponse css_response(url);
  css_response.SetHttpStatusCode(200);
  css_response.SetMimeType(AtomicString("text/css"));
  css_resource->ResponseReceived(css_response);
  const std::string_view kCssBody = "/* cached */ .a { color: red; }";
  css_resource->AppendData(base::span(kCssBody));
  css_resource->FinishForTest();
  MemoryCache::Get()->Add(css_resource);

  String content;
  bool base64_encoded = true;
  bool loading_failed = true;
  EXPECT_TRUE(network_agent()->FetchResourceContent(
      &GetDocument(), url, &content, &base64_encoded, &loading_failed,
      ResourceType::kCSSStyleSheet));
  EXPECT_EQ(content, String(kCssBody));
  EXPECT_FALSE(base64_encoded);
  EXPECT_FALSE(loading_failed);

  url_test_helpers::RegisterMockedURLUnregister(url);
}

TEST_F(InspectorNetworkAgentTest,
       FetchResourceContentPreservesLoadingFailedForEvictedHttpError) {
  // Use tiny buffer limits so the 404 body is evicted from NetworkResourcesData
  // while leaving the ResourceData entry with HttpStatusCode() == 404.
  network_agent()->enable(/*total_buffer_size=*/10,
                          /*resource_buffer_size=*/5, std::nullopt,
                          std::nullopt, std::nullopt);

  const KURL url("https://example.com/evicted-404.css");
  ResourceRequest request(url);
  request.SetInspectorId(301);
  request.SetReferrerString(Referrer::NoReferrer());
  request.SetPriority(ResourceLoadPriority::kMedium);
  ResourceLoaderOptions options(/*world_for_csp=*/nullptr);

  network_agent()->WillSendRequest(
      GetDocument().GetExecutionContext(), document_loader(),
      KURL("https://example.com/"), request, ResourceResponse(), options,
      ResourceType::kCSSStyleSheet, RenderBlockingBehavior::kNonBlocking,
      base::TimeTicks::Now());

  // Pass an unloaded CSSStyleSheetResource so DidReceiveResourceResponse()
  // records the entry as kStylesheetResource while CachedResourceContent()
  // still cannot read from it.
  CSSStyleSheetResource* css_resource =
      CSSStyleSheetResource::CreateForTest(url, Utf8Encoding());

  ResourceResponse response(url);
  response.SetHttpStatusCode(404);
  response.SetMimeType(AtomicString("text/css"));
  network_agent()->DidReceiveResourceResponse(301, document_loader(), response,
                                              css_resource);

  const std::string_view kErrorBody = "404 Not Found body exceeding limit";
  network_agent()->DidReceiveData(
      301, document_loader(),
      base::SpanOrSize<const char>(base::span(kErrorBody)));
  network_agent()->DidFinishLoading(301, document_loader(),
                                    base::TimeTicks::Now(), kErrorBody.size(),
                                    kErrorBody.size(), kErrorBody.size());

  String content = "stale";
  bool base64_encoded = false;
  bool loading_failed = false;
  EXPECT_FALSE(network_agent()->FetchResourceContent(
      &GetDocument(), url, &content, &base64_encoded, &loading_failed,
      ResourceType::kCSSStyleSheet));
  EXPECT_TRUE(loading_failed);
  EXPECT_EQ(content, "stale");
}

TEST_F(InspectorNetworkAgentTest,
       FetchResourceContentReturnsFalseWhenEntryHasNoContentOrCachedResource) {
  const KURL url("https://example.com/unbuffered.js");
  ResourceRequest request(url);
  request.SetInspectorId(302);
  request.SetReferrerString(Referrer::NoReferrer());
  request.SetPriority(ResourceLoadPriority::kMedium);
  ResourceLoaderOptions options(/*world_for_csp=*/nullptr);

  // Use kScript so DidReceiveResourceResponse() preserves the saved resource
  // type even when cached_resource is nullptr, leaving an entry that matches
  // the URL and type filter with neither HasContent() nor CachedResource().
  network_agent()->WillSendRequest(
      GetDocument().GetExecutionContext(), document_loader(),
      KURL("https://example.com/"), request, ResourceResponse(), options,
      ResourceType::kScript, RenderBlockingBehavior::kNonBlocking,
      base::TimeTicks::Now());

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetMimeType(AtomicString("application/javascript"));
  network_agent()->DidReceiveResourceResponse(302, document_loader(), response,
                                              /*cached_resource=*/nullptr);

  String content = "stale";
  bool base64_encoded = false;
  bool loading_failed = false;
  EXPECT_FALSE(network_agent()->FetchResourceContent(
      &GetDocument(), url, &content, &base64_encoded, &loading_failed,
      ResourceType::kScript));
  EXPECT_FALSE(loading_failed);
  EXPECT_EQ(content, "stale");
}

TEST_F(InspectorNetworkAgentTest,
       FetchResourceContentPrefersValidEntryOverFailedEntry) {
  const KURL url("https://example.com/multi.css");
  auto record_stylesheet = [&](uint64_t id, int status_code,
                               CSSStyleSheetResource* cached_resource) {
    ResourceRequest request(url);
    request.SetInspectorId(id);
    request.SetReferrerString(Referrer::NoReferrer());
    request.SetPriority(ResourceLoadPriority::kMedium);
    ResourceLoaderOptions options(/*world_for_csp=*/nullptr);
    network_agent()->WillSendRequest(
        GetDocument().GetExecutionContext(), document_loader(),
        KURL("https://example.com/"), request, ResourceResponse(), options,
        ResourceType::kCSSStyleSheet, RenderBlockingBehavior::kNonBlocking,
        base::TimeTicks::Now());

    ResourceResponse response(url);
    response.SetHttpStatusCode(status_code);
    response.SetMimeType(AtomicString("text/css"));
    network_agent()->DidReceiveResourceResponse(id, document_loader(), response,
                                                cached_resource);
  };

  // Entry 1: CachedResource without ErrorOccurred() but with HTTP 404 status.
  CSSStyleSheetResource* http_error_resource =
      CSSStyleSheetResource::CreateForTest(url, Utf8Encoding());
  ResourceResponse error_response(url);
  error_response.SetHttpStatusCode(404);
  error_response.SetMimeType(AtomicString("text/css"));
  http_error_resource->ResponseReceived(error_response);
  const std::string_view kErrorCss = "/* 404 */";
  http_error_resource->AppendData(base::span(kErrorCss));
  http_error_resource->FinishForTest();
  ASSERT_FALSE(http_error_resource->ErrorOccurred());
  record_stylesheet(303, 404, http_error_resource);

  // When only an HTTP-error CachedResource entry exists, FetchResourceContent()
  // returns its content with loadingFailed = true.
  String content;
  bool base64_encoded = false;
  bool loading_failed = false;
  EXPECT_TRUE(network_agent()->FetchResourceContent(
      &GetDocument(), url, &content, &base64_encoded, &loading_failed,
      ResourceType::kCSSStyleSheet));
  EXPECT_EQ(content, String(kErrorCss));
  EXPECT_TRUE(loading_failed);

  // Entry 2: kLoadError resource (IsLoaded() == true, EncodedSize() == 0).
  CSSStyleSheetResource* load_error_resource =
      CSSStyleSheetResource::CreateForTest(url, Utf8Encoding());
  load_error_resource->FinishAsError(
      ResourceError::Failure(url),
      base::MakeRefCounted<scheduler::FakeTaskRunner>().get());
  ASSERT_TRUE(load_error_resource->IsLoaded());
  ASSERT_TRUE(load_error_resource->ErrorOccurred());
  record_stylesheet(304, 0, load_error_resource);

  // Entry 3: Valid 200 CSSStyleSheetResource for the same URL.
  CSSStyleSheetResource* valid_resource =
      CSSStyleSheetResource::CreateForTest(url, Utf8Encoding());
  ResourceResponse ok_response(url);
  ok_response.SetHttpStatusCode(200);
  ok_response.SetMimeType(AtomicString("text/css"));
  valid_resource->ResponseReceived(ok_response);
  const std::string_view kValidCss = "/* ok */ .target { color: red; }";
  valid_resource->AppendData(base::span(kValidCss));
  valid_resource->FinishForTest();
  record_stylesheet(305, 200, valid_resource);

  content = "";
  base64_encoded = true;
  loading_failed = true;
  EXPECT_TRUE(network_agent()->FetchResourceContent(
      &GetDocument(), url, &content, &base64_encoded, &loading_failed,
      ResourceType::kCSSStyleSheet));
  EXPECT_EQ(content, String(kValidCss));
  EXPECT_FALSE(base64_encoded);
  EXPECT_FALSE(loading_failed);
}

}  // namespace blink
