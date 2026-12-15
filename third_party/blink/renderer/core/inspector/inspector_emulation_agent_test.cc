// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/inspector_emulation_agent.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "media/media_buildflags.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/buildflags.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/cpu_performance.mojom-blink.h"
#include "third_party/blink/public/mojom/devtools/devtools_agent.mojom-blink.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom-blink.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/inspector/devtools_agent.h"
#include "third_party/blink/renderer/core/inspector/devtools_session.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/inspector_css_agent.h"
#include "third_party/blink/renderer/core/inspector/inspector_dom_agent.h"
#include "third_party/blink/renderer/core/inspector/inspector_network_agent.h"
#include "third_party/blink/renderer/core/inspector/inspector_resource_container.h"
#include "third_party/blink/renderer/core/inspector/inspector_resource_content_loader.h"
#include "third_party/blink/renderer/core/inspector/inspector_session_state.h"
#include "third_party/blink/renderer/core/inspector/inspector_task_runner.h"
#include "third_party/blink/renderer/core/inspector/main_thread_debugger.h"
#include "third_party/blink/renderer/core/inspector/protocol/dom.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/scheduler/public/page_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_cpu_throttler.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_test_delegate.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/inspector_protocol/crdtp/json.h"
#include "third_party/inspector_protocol/crdtp/span.h"

namespace blink {

namespace {

String BuildExpectedAcceptHeader(bool include_webp, bool include_avif) {
  StringBuilder sb;
#if BUILDFLAG(ENABLE_JXL_DECODER)
  if (base::FeatureList::IsEnabled(blink::features::kJXLImageFormat)) {
    sb.Append("image/jxl,");
  }
#endif
#if BUILDFLAG(ENABLE_DAV1D_DECODER)
  if (include_avif) {
    sb.Append("image/avif,");
  }
#endif
  if (include_webp) {
    sb.Append("image/webp,");
  }
  sb.Append("image/apng,image/svg+xml,image/*,*/*;q=0.8");
  return sb.ReleaseString();
}

class DummyFrontendChannel : public protocol::FrontendChannel {
 public:
  void SendProtocolResponse(
      int call_id,
      std::unique_ptr<protocol::Serializable> message) override {}
  void SendProtocolNotification(
      std::unique_ptr<protocol::Serializable> message) override {}
  void FlushProtocolNotifications() override {}
};

class InspectorEmulationAgentTest : public testing::Test {};

TEST_F(InspectorEmulationAgentTest, ModifiesAcceptHeader) {
  HashSet<String> disabled_types;

  EXPECT_EQ(InspectorEmulationAgent::OverrideAcceptImageHeader(&disabled_types),
            BuildExpectedAcceptHeader(/*include_webp=*/true,
                                      /*include_avif=*/true));

  disabled_types.insert("image/webp");
  EXPECT_EQ(InspectorEmulationAgent::OverrideAcceptImageHeader(&disabled_types),
            BuildExpectedAcceptHeader(/*include_webp=*/false,
                                      /*include_avif=*/true));

  disabled_types.insert("image/avif");
  EXPECT_EQ(InspectorEmulationAgent::OverrideAcceptImageHeader(&disabled_types),
            BuildExpectedAcceptHeader(/*include_webp=*/false,
                                      /*include_avif=*/false));

  disabled_types.erase("image/webp");
  EXPECT_EQ(InspectorEmulationAgent::OverrideAcceptImageHeader(&disabled_types),
            BuildExpectedAcceptHeader(/*include_webp=*/true,
                                      /*include_avif=*/false));
}

// Fuchsia does not support CPU throttling.
#if !BUILDFLAG(IS_FUCHSIA)
TEST_F(InspectorEmulationAgentTest, MultiSessionCPUThrottlingRestoreTest) {
  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper helper_;
  WebViewImpl* web_view = helper_.Initialize();
  WebLocalFrameImpl* web_frame = web_view->MainFrameImpl();
  LocalFrame* frame = web_frame->GetFrame();
  auto* virtual_time_controller =
      web_view->Scheduler()->GetVirtualTimeController();

  DummyFrontendChannel channel_a;
  protocol::UberDispatcher dispatcher_a(&channel_a);
  auto reattach_state_a = mojom::blink::DevToolsSessionState::New();
  InspectorSessionState session_state_a(std::move(reattach_state_a));

  auto* agent_a = MakeGarbageCollected<InspectorEmulationAgent>(
      web_frame, *virtual_time_controller);
  agent_a->Init(frame->GetProbeSink(), &dispatcher_a, &session_state_a,
                V8SessionHolder());

  DummyFrontendChannel channel_b;
  protocol::UberDispatcher dispatcher_b(&channel_b);
  auto reattach_state_b = mojom::blink::DevToolsSessionState::New();
  InspectorSessionState session_state_b(std::move(reattach_state_b));

  auto* agent_b = MakeGarbageCollected<InspectorEmulationAgent>(
      web_frame, *virtual_time_controller);
  agent_b->Init(frame->GetProbeSink(), &dispatcher_b, &session_state_b,
                V8SessionHolder());

  // Initially, throttling thread should not exist (no throttling active).
  EXPECT_DOUBLE_EQ(blink::scheduler::ThreadCPUThrottler::GetInstance()
                       ->GetThrottlingRateForTesting(),
                   1.0);

  // Session A sets CPU throttling rate to 4.0.
  agent_a->setCPUThrottlingRate(4.0);

  // Throttling thread must now be running target-wide at 400%.
  EXPECT_DOUBLE_EQ(blink::scheduler::ThreadCPUThrottler::GetInstance()
                       ->GetThrottlingRateForTesting(),
                   4.0);

  // Since agent_b has the default CPU throttling rate of 1.0, disable() should
  // NOT reset the global throttling state.
  agent_b->disable();

  // Throttling state target-wide must remain active at 400% (from Session A)!
  EXPECT_DOUBLE_EQ(blink::scheduler::ThreadCPUThrottler::GetInstance()
                       ->GetThrottlingRateForTesting(),
                   4.0);

  // Similarly, Restore() should NOT reset the global throttling state.
  agent_b->Restore();

  // Throttling state target-wide must remain active at 400% (from Session A)!
  EXPECT_DOUBLE_EQ(blink::scheduler::ThreadCPUThrottler::GetInstance()
                       ->GetThrottlingRateForTesting(),
                   4.0);

  // Disable agent_a. Throttler thread is destroyed since A's disable resets
  // rate to 1.
  agent_a->disable();
  EXPECT_DOUBLE_EQ(blink::scheduler::ThreadCPUThrottler::GetInstance()
                       ->GetThrottlingRateForTesting(),
                   1.0);

  agent_a->Dispose();
  agent_b->Dispose();
  helper_.Reset();
}
#endif

TEST_F(InspectorEmulationAgentTest, CPUPerformanceOverrideRestoreAndDisable) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper helper;
  WebViewImpl* web_view = helper.Initialize();
  WebLocalFrameImpl* web_frame = web_view->MainFrameImpl();
  LocalFrame* frame = web_frame->GetFrame();
  auto* virtual_time_controller =
      web_view->Scheduler()->GetVirtualTimeController();

  DummyFrontendChannel channel;
  protocol::UberDispatcher dispatcher(&channel);
  auto reattach_state = mojom::blink::DevToolsSessionState::New();
  InspectorSessionState session_state(std::move(reattach_state));

  auto* agent = MakeGarbageCollected<InspectorEmulationAgent>(
      web_frame, *virtual_time_controller);
  agent->Init(frame->GetProbeSink(), &dispatcher, &session_state,
              V8SessionHolder());

  // Without an override.
  mojom::blink::PerformanceTier tier = mojom::blink::PerformanceTier::kUltra;
  probe::ApplyCPUPerformanceOverride(frame->GetProbeSink(), tier);
  EXPECT_EQ(mojom::blink::PerformanceTier::kUltra, tier);

  // With an override.
  EXPECT_TRUE(agent->setCPUPerformanceOverride("low").IsSuccess());
  tier = mojom::blink::PerformanceTier::kUltra;
  probe::ApplyCPUPerformanceOverride(frame->GetProbeSink(), tier);
  EXPECT_EQ(mojom::blink::PerformanceTier::kLow, tier);

  // Restore() should maintain the override.
  agent->Restore();
  tier = mojom::blink::PerformanceTier::kUltra;
  probe::ApplyCPUPerformanceOverride(frame->GetProbeSink(), tier);
  EXPECT_EQ(mojom::blink::PerformanceTier::kLow, tier);

  // disable() should clear the override.
  agent->disable();
  tier = mojom::blink::PerformanceTier::kUltra;
  probe::ApplyCPUPerformanceOverride(frame->GetProbeSink(), tier);
  EXPECT_EQ(mojom::blink::PerformanceTier::kUltra, tier);

  agent->Dispose();
  helper.Reset();
}

class MutatingBodyLoader : public WebNavigationBodyLoader {
 public:
  MutatingBodyLoader(InspectorEmulationAgent* agent,
                     LocalFrame* frame,
                     Persistent<DocumentLoader>* loader2)
      : agent_(agent), frame_(frame), loader2_(loader2) {}

  void SetTestReady(bool ready) { test_ready_ = ready; }

  void SetDefersLoading(WebLoaderFreezeMode mode) override {
    if (test_ready_ && mode == WebLoaderFreezeMode::kNone && !mutated_) {
      mutated_ = true;
      double base_ms = 0;
      agent_->setVirtualTimePolicy(
          protocol::Emulation::VirtualTimePolicyEnum::Pause, std::nullopt,
          std::nullopt, std::nullopt, &base_ms);

      auto params2 = std::make_unique<WebNavigationParams>();
      params2->url = WebURL(KURL("https://example.com/test2.html"));
      *loader2_ = MakeGarbageCollected<DocumentLoader>(
          frame_, kWebNavigationTypeOther, std::move(params2), nullptr,
          nullptr);

      for (int i = 0; i < 50; ++i) {
        agent_->WillCommitLoad(frame_, *loader2_);
      }
    }
  }

  void StartLoadingBody(Client*) override {}
  BodyLoaderType GetType() const override { return BodyLoaderType::kStatic; }

 private:
  Persistent<InspectorEmulationAgent> agent_;
  Persistent<LocalFrame> frame_;
  raw_ptr<Persistent<DocumentLoader>, UnprotectedInRelease | DanglingUntriaged>
      loader2_;
  bool mutated_ = false;
  bool test_ready_ = false;
};

TEST_F(InspectorEmulationAgentTest, VirtualTimePolicyIteratorInvalidation) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper helper;
  WebViewImpl* web_view = helper.Initialize();
  WebLocalFrameImpl* web_frame = web_view->MainFrameImpl();
  LocalFrame* frame = web_frame->GetFrame();
  auto* virtual_time_controller =
      web_view->Scheduler()->GetVirtualTimeController();

  DummyFrontendChannel channel;
  protocol::UberDispatcher dispatcher(&channel);
  auto reattach_state = mojom::blink::DevToolsSessionState::New();
  InspectorSessionState session_state(std::move(reattach_state));

  auto* agent = MakeGarbageCollected<InspectorEmulationAgent>(
      web_frame, *virtual_time_controller);
  agent->Init(frame->GetProbeSink(), &dispatcher, &session_state,
              V8SessionHolder());

  double base_ms = 0;
  agent->setVirtualTimePolicy(protocol::Emulation::VirtualTimePolicyEnum::Pause,
                              std::nullopt, std::nullopt, std::nullopt,
                              &base_ms);

  Persistent<DocumentLoader> loader2;
  auto body_loader =
      std::make_unique<MutatingBodyLoader>(agent, frame, &loader2);
  MutatingBodyLoader* body_loader_ptr = body_loader.get();

  auto params1 = std::make_unique<WebNavigationParams>();
  params1->url = WebURL(KURL("https://example.com/test1.html"));
  params1->body_loader = std::move(body_loader);

  auto* loader1 = MakeGarbageCollected<DocumentLoader>(
      frame, kWebNavigationTypeOther, std::move(params1), nullptr, nullptr);
  loader1->StartLoading();

  agent->WillCommitLoad(frame, loader1);

  body_loader_ptr->SetTestReady(true);

  agent->setVirtualTimePolicy(
      protocol::Emulation::VirtualTimePolicyEnum::Advance, 100.0, std::nullopt,
      std::nullopt, &base_ms);

  loader1->SetSentDidFinishLoad();
  loader1->StopLoading();
  loader1->DetachFromFrame(false);

  if (loader2) {
    loader2->SetSentDidFinishLoad();
    loader2->StopLoading();
    loader2->DetachFromFrame(false);
  }

  virtual_time_controller->DisableVirtualTimeForTesting();
  agent->disable();
  agent->Dispose();
  helper.Reset();
}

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

class RecordingDevToolsSessionHost final
    : public mojom::blink::DevToolsSessionHost {
 public:
  void DispatchProtocolResponse(
      mojom::blink::DevToolsMessagePtr message,
      int32_t call_id,
      mojom::blink::RendererOriginatingSessionStatePtr) override {
    responses_.emplace_back(
        call_id, String::FromUtf8(base::span<const uint8_t>(message->data)));
  }
  void DispatchProtocolNotification(
      mojom::blink::DevToolsMessagePtr,
      mojom::blink::RendererOriginatingSessionStatePtr) override {}
  void ReportNetworkEvent(mojom::blink::DevToolsNetworkEventPtr) override {}

  const Vector<std::pair<int32_t, String>>& Responses() const {
    return responses_;
  }

 private:
  Vector<std::pair<int32_t, String>> responses_;
};

class EmulationAndCSSSessionClient final
    : public GarbageCollected<EmulationAndCSSSessionClient>,
      public DevToolsAgent::Client {
 public:
  EmulationAndCSSSessionClient(WebLocalFrameImpl* web_frame,
                               VirtualTimeController* virtual_time_controller)
      : web_frame_(web_frame),
        virtual_time_controller_(virtual_time_controller) {}

  void Trace(Visitor* visitor) const override {
    visitor->Trace(web_frame_);
    visitor->Trace(session_);
    visitor->Trace(dom_agent_);
    visitor->Trace(emulation_agent_);
    DevToolsAgent::Client::Trace(visitor);
  }

  void AttachSession(DevToolsSession* session, bool restore) override {
    session_ = session;
    LocalFrame* frame = web_frame_->GetFrame();
    v8::Isolate* isolate = frame->GetPage()->GetAgentGroupScheduler().Isolate();
    MainThreadDebugger* debugger = MainThreadDebugger::Instance(isolate);
    session->ConnectToV8(debugger->GetV8Inspector(),
                         debugger->ContextGroupId(frame));
    auto* inspected_frames = MakeGarbageCollected<InspectedFrames>(frame);
    dom_agent_ =
        session->CreateAndAppend<InspectorDOMAgent>(isolate, inspected_frames);
    dom_agent_->FrameDocumentUpdated(frame);
    auto* network_agent = session->CreateAndAppend<InspectorNetworkAgent>(
        inspected_frames, nullptr, /*client_is_trusted=*/true);
    session->CreateAndAppend<InspectorCSSAgent>(
        dom_agent_, inspected_frames, network_agent,
        MakeGarbageCollected<InspectorResourceContentLoader>(frame),
        MakeGarbageCollected<InspectorResourceContainer>(inspected_frames));
    emulation_agent_ = session->CreateAndAppend<InspectorEmulationAgent>(
        web_frame_, *virtual_time_controller_);
  }

  void DetachSession(DevToolsSession*) override {
    session_ = nullptr;
    dom_agent_ = nullptr;
    emulation_agent_ = nullptr;
  }

  void InspectElement(const gfx::Point&) override {}
  void DebuggerTaskStarted() override {}
  void DebuggerTaskFinished() override {}

  DevToolsSession* Session() { return session_; }
  InspectorDOMAgent* DomAgent() { return dom_agent_; }
  InspectorEmulationAgent* EmulationAgent() { return emulation_agent_; }

 private:
  Member<WebLocalFrameImpl> web_frame_;
  raw_ptr<VirtualTimeController> virtual_time_controller_;
  Member<DevToolsSession> session_;
  Member<InspectorDOMAgent> dom_agent_;
  Member<InspectorEmulationAgent> emulation_agent_;
};

// Regression test for crbug.com/581395122.
TEST_F(InspectorEmulationAgentTest,
       SetScriptExecutionDisabledDuringInterruptFlushesBeforeNextCommand) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper helper;
  WebViewImpl* web_view = helper.Initialize();
  WebLocalFrameImpl* web_frame = web_view->MainFrameImpl();
  LocalFrame* frame = web_frame->GetFrame();
  Document* doc = frame->GetDocument();
  doc->GetSettings()->SetScriptEnabled(true);

  NoopDevToolsAgentHost agent_host;
  mojo::AssociatedReceiver<mojom::blink::DevToolsAgentHost> agent_host_receiver(
      &agent_host);
  mojo::AssociatedRemote<mojom::blink::DevToolsAgent> agent_remote;
  RecordingDevToolsSessionHost session_host;
  mojo::AssociatedReceiver<mojom::blink::DevToolsSessionHost>
      session_host_receiver(&session_host);
  mojo::AssociatedRemote<mojom::blink::DevToolsSession> session_remote;
  mojo::PendingRemote<mojom::blink::DevToolsSession> io_session_remote;

  auto* client = MakeGarbageCollected<EmulationAndCSSSessionClient>(
      web_frame, web_view->Scheduler()->GetVirtualTimeController());
  auto* devtools_agent = MakeGarbageCollected<DevToolsAgent>(
      client, MakeGarbageCollected<InspectedFrames>(frame),
      frame->GetProbeSink(), frame->GetInspectorTaskRunner(),
      frame->GetTaskRunner(TaskType::kInternalInspector));
  base::ScopedClosureRunner cleanup(base::BindOnce(
      [](Persistent<DevToolsAgent> agent,
         frame_test_helpers::WebViewHelper* web_view_helper) {
        agent->Dispose();
        test::RunPendingTasks();
        web_view_helper->Reset();
      },
      WrapPersistent(devtools_agent), &helper));

  devtools_agent->BindReceiver(
      agent_host_receiver.BindNewEndpointAndPassDedicatedRemote(),
      agent_remote.BindNewEndpointAndPassDedicatedReceiver(),
      frame->GetTaskRunner(TaskType::kInternalInspector));

  auto reattach_state = mojom::blink::DevToolsSessionState::New();
  reattach_state->browser_originating_session_state =
      mojom::blink::BrowserOriginatingSessionState::New();
  static_cast<mojom::blink::DevToolsAgent*>(devtools_agent)
      ->AttachDevToolsSession(
          session_host_receiver.BindNewEndpointAndPassDedicatedRemote(),
          session_remote.BindNewEndpointAndPassDedicatedReceiver(),
          io_session_remote.InitWithNewPipeAndPassReceiver(),
          std::move(reattach_state),
          /*client_expects_binary_responses=*/false,
          /*client_is_trusted=*/true,
          /*session_id=*/String(),
          /*session_waits_for_debugger=*/false);
  test::RunPendingTasks();

  DevToolsSession* session = client->Session();
  InspectorEmulationAgent* emulation_agent = client->EmulationAgent();
  ASSERT_TRUE(session);
  ASSERT_TRUE(emulation_agent);

  auto dispatch_json = [&](int call_id, const char* method,
                           const std::string& json) {
    std::vector<uint8_t> cbor;
    ASSERT_TRUE(
        crdtp::json::ConvertJSONToCBOR(crdtp::SpanFrom(json), &cbor).ok());
    static_cast<mojom::blink::DevToolsSession*>(session)
        ->DispatchProtocolCommand(call_id, String(method), cbor, String());
  };

  dispatch_json(1, "DOM.enable", R"({"id":1,"method":"DOM.enable"})");
  dispatch_json(2, "CSS.enable", R"({"id":2,"method":"CSS.enable"})");
  test::RunPendingTasks();

  doc->body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>input:invalid { color: rgb(255, 0, 0); }</style>
    <style>@media (scripting: none) { #target { color: rgb(0, 128, 0); } }</style>
    <input id="input" pattern="[a-z]+" value="12345">
    <div id="target"></div>
  )HTML");
  doc->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  auto* input =
      To<HTMLInputElement>(doc->getElementById(AtomicString("input")));
  Element* target = doc->getElementById(AtomicString("target"));
  ASSERT_TRUE(input);
  ASSERT_TRUE(target);
  ASSERT_NE(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));

  std::unique_ptr<protocol::DOM::Node> dom_root;
  ASSERT_TRUE(client->DomAgent()
                  ->getDocument(std::nullopt, std::nullopt, &dom_root)
                  .IsSuccess());
  int target_node_id = 0;
  ASSERT_TRUE(
      client->DomAgent()
          ->querySelector(dom_root->getNodeId(), "#target", &target_node_id)
          .IsSuccess());
  ASSERT_GT(target_node_id, 0);

  // Dirty `#input` so style recalc runs `ScriptRegexp::Match()` and services
  // the queued V8 interrupt mid-recalc.
  input->SetValue("67890");
  input->SetNeedsStyleRecalc(kLocalStyleChange,
                             StyleChangeReasonForTracing::Create("test"));

  bool interrupt_ran = false;
  frame->GetInspectorTaskRunner()->AppendTask(CrossThreadBindOnce(
      [](Document* document, InspectorEmulationAgent* agent,
         bool* interrupt_ran) {
        *interrupt_ran = true;
        EXPECT_TRUE(InspectorTaskRunner::IsInterruptingOnCurrentThread());
        EXPECT_TRUE(document->InStyleRecalc());
        EXPECT_TRUE(agent->setScriptExecutionDisabled(true).IsSuccess());
        // `script_enabled_` updates synchronously while `kMediaQuery`
        // invalidation is deferred via
        // `Page::ScopedDeferMediaQueryInvalidation`.
        EXPECT_FALSE(document->GetSettings()->GetScriptEnabled());
        EXPECT_FALSE(document->GetStyleEngine().NeedsActiveStyleUpdate());
      },
      MakeUnwrappingCrossThreadHandle(doc),
      MakeUnwrappingCrossThreadHandle(emulation_agent),
      CrossThreadUnretained(&interrupt_ran)));

  doc->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_TRUE(interrupt_ran);
  EXPECT_FALSE(doc->GetSettings()->GetScriptEnabled());
  // Deferred `DefaultTaskRunner` task has not run yet.
  EXPECT_FALSE(doc->GetStyleEngine().NeedsActiveStyleUpdate());

  // Immediately dispatch a normal `CSS.getComputedStyleForNode` command BEFORE
  // running pending tasks: `DevToolsSession::DispatchProtocolCommandImpl()`
  // must flush the deferred media-query invalidation first so the response
  // observes the updated `@media (scripting: none)` rule.
  std::string get_computed_cmd =
      R"({"id":3,"method":"CSS.getComputedStyleForNode","params":{"nodeId":)" +
      base::NumberToString(target_node_id) + "}}";
  dispatch_json(3, "CSS.getComputedStyleForNode", get_computed_cmd);
  test::RunPendingTasks();

  String computed_response;
  for (const auto& [call_id, payload] : session_host.Responses()) {
    if (call_id == 3) {
      computed_response = payload;
    }
  }
  ASSERT_FALSE(computed_response.IsNull());
  EXPECT_TRUE(computed_response.contains("rgb(0, 128, 0)"))
      << computed_response;
}

}  // namespace

}  // namespace blink
