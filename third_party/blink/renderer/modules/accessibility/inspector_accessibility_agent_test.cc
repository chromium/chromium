// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/accessibility/inspector_accessibility_agent.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/location.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/inspector/identifiers_factory.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/inspector_dom_agent.h"
#include "third_party/blink/renderer/core/inspector/inspector_session_state.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

class RecordingFrontendChannel : public protocol::FrontendChannel {
 public:
  void SendProtocolResponse(
      int call_id,
      std::unique_ptr<protocol::Serializable> message) override {}
  void SendProtocolNotification(
      std::unique_ptr<protocol::Serializable> message) override {
    std::vector<uint8_t> bytes = message->Serialize();
    std::string_view serialized(reinterpret_cast<const char*>(bytes.data()),
                                bytes.size());
    if (serialized.find("Accessibility.nodesUpdated") !=
        std::string_view::npos) {
      ++nodes_updated_count_;
    }
  }
  void FlushProtocolNotifications() override {}

  int nodes_updated_count() const { return nodes_updated_count_; }

 private:
  int nodes_updated_count_ = 0;
};

// Minimal `ChromeClient` that runs a real lifecycle update whenever Blink
// requests a visual update (e.g. from `InspectorAccessibilityAgent`'s
// `DocumentTimer` via `AXObjectCacheImpl::ScheduleAXUpdate`).
class SchedulingChromeClient final : public EmptyChromeClient {
 public:
  void ScheduleAnimation(const LocalFrameView* frame_view,
                         cc::BeginMainFrameReason reason,
                         base::TimeDelta delay,
                         bool urgent) override {
    if (!frame_view) {
      return;
    }
    Document* document = frame_view->GetFrame().GetDocument();
    if (!document || !document->IsActive()) {
      return;
    }
    ++schedule_animation_count_;
    if (frame_pending_) {
      return;
    }
    frame_pending_ = true;
    document->GetTaskRunner(TaskType::kInternalTest)
        ->PostDelayedTask(
            FROM_HERE,
            BindOnce(&SchedulingChromeClient::RunFrame,
                     WrapWeakPersistent(this), WrapWeakPersistent(document)),
            delay);
  }

  int schedule_animation_count() const { return schedule_animation_count_; }

 private:
  void RunFrame(Document* document) {
    frame_pending_ = false;
    if (!document || !document->IsActive() || !document->View()) {
      return;
    }
    document->View()->UpdateAllLifecyclePhasesForTest();
  }

  bool frame_pending_ = false;
  int schedule_animation_count_ = 0;
};

}  // namespace

class InspectorAccessibilityAgentTest : public PageTestBase {};

class InspectorAccessibilityAgentMockTimeTest : public PageTestBase {
 public:
  InspectorAccessibilityAgentMockTimeTest()
      : PageTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  void SetUp() override {
    chrome_client_ = MakeGarbageCollected<SchedulingChromeClient>();
    SetupPageWithClients(chrome_client_.Get());
  }

  void TearDown() override {
    if (agent_) {
      agent_->disable();
      agent_->Dispose();
      agent_ = nullptr;
    }
    dispatcher_.reset();
    session_state_.reset();
    chrome_client_ = nullptr;
    PageTestBase::TearDown();
  }

  AXObject* SetUpEnabledAgent(const char* body_html) {
    SetBodyInnerHTML(body_html);

    auto* inspected_frames =
        MakeGarbageCollected<InspectedFrames>(GetDocument().GetFrame());
    agent_ = MakeGarbageCollected<InspectorAccessibilityAgent>(
        inspected_frames, MakeGarbageCollected<InspectorDOMAgent>(
                              GetDocument().GetExecutionContext()->GetIsolate(),
                              inspected_frames));
    dispatcher_ = std::make_unique<protocol::UberDispatcher>(&channel_);
    session_state_ = std::make_unique<InspectorSessionState>(
        mojom::blink::DevToolsSessionState::New());
    agent_->Init(GetDocument().GetFrame()->GetProbeSink(), dispatcher_.get(),
                 session_state_.get(), V8SessionHolder(),
                 ClientIsTrusted(true));

    EXPECT_TRUE(agent_->enable().IsSuccess());
    std::unique_ptr<protocol::Accessibility::AXNode> root_node;
    EXPECT_TRUE(agent_->getRootAXNode(std::nullopt, &root_node).IsSuccess());
    EXPECT_TRUE(GetDocument().IsLoadCompleted());

    // Advance past any initial deferred accessibility delay so each test starts
    // with no pending timers and a clean notification count.
    FastForwardBy(base::Milliseconds(300));
    EXPECT_EQ(0, channel_.nodes_updated_count());

    auto* cache = To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
    return cache ? cache->Root() : nullptr;
  }

  Persistent<SchedulingChromeClient> chrome_client_;
  RecordingFrontendChannel channel_;
  std::unique_ptr<protocol::UberDispatcher> dispatcher_;
  std::unique_ptr<InspectorSessionState> session_state_;
  Persistent<InspectorAccessibilityAgent> agent_;
};

// Without cleanup for a disabled agent, Dispose() leaves the AXContext
// created by a one-shot request alive until GC finalizes the agent.
TEST_F(InspectorAccessibilityAgentTest,
       DisableClearsContextCreatedWithoutEnable) {
  auto* inspected_frames =
      MakeGarbageCollected<InspectedFrames>(GetDocument().GetFrame());
  auto* agent = MakeGarbageCollected<InspectorAccessibilityAgent>(
      inspected_frames,
      MakeGarbageCollected<InspectorDOMAgent>(
          GetDocument().GetExecutionContext()->GetIsolate(), inspected_frames));

  std::unique_ptr<protocol::Array<protocol::Accessibility::AXNode>> nodes;
  ASSERT_TRUE(
      agent->getFullAXTree(std::nullopt, std::nullopt, &nodes).IsSuccess());
  ASSERT_TRUE(GetDocument().ExistingAXObjectCache());

  agent->Dispose();

  EXPECT_FALSE(GetDocument().ExistingAXObjectCache());
}

// A node's description depends on where its name came from: text that names
// the node is not repeated as its description.
TEST_F(InspectorAccessibilityAgentTest, DescriptionDoesNotRepeatName) {
  SetBodyInnerHTML(R"HTML(
    <button id="title" title="Save file"></button>
    <button id="label" aria-label="Save" title="Save file"></button>
    <details><summary id="summary">More info</summary>Hidden</details>
  )HTML");

  auto* inspected_frames =
      MakeGarbageCollected<InspectedFrames>(GetDocument().GetFrame());
  auto* agent = MakeGarbageCollected<InspectorAccessibilityAgent>(
      inspected_frames,
      MakeGarbageCollected<InspectorDOMAgent>(
          GetDocument().GetExecutionContext()->GetIsolate(), inspected_frames));
  std::unique_ptr<protocol::Array<protocol::Accessibility::AXNode>> nodes;
  ASSERT_TRUE(
      agent->getFullAXTree(std::nullopt, std::nullopt, &nodes).IsSuccess());

  // Returns the description of the AXNode for the element with `id`.
  auto description_of = [&](const char* id) -> std::string {
    const int backend_node_id =
        IdentifiersFactory::IntIdForNode(GetElementById(id));
    for (const auto& node : *nodes) {
      if (node->getBackendDOMNodeId(0) != backend_node_id) {
        continue;
      }
      String description;
      if (protocol::Accessibility::AXValue* value =
              node->getDescription(nullptr)) {
        value->getValue()->asString(&description);
      }
      return description.Utf8();
    }
    ADD_FAILURE() << "No AXNode for #" << id;
    return std::string();
  };

  // Named from its title, so the title is not also its description.
  EXPECT_EQ("", description_of("title"));
  // Named from aria-label, so the title is its description.
  EXPECT_EQ("Save file", description_of("label"));
  // Named from its contents, so a summary does not repeat them.
  EXPECT_EQ("", description_of("summary"));

  agent->Dispose();
}

TEST_F(InspectorAccessibilityAgentMockTimeTest,
       NodesUpdatedThrottlePersistsAfterSecondSync) {
  AXObject* root =
      SetUpEnabledAgent(R"HTML(<button id="btn">Click</button>)HTML");
  ASSERT_TRUE(root);

  // First sync fires immediately at t = 0 ms and arms the 260 ms timer.
  agent_->AXObjectModified(root, /*subtree=*/false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1, channel_.nodes_updated_count());

  // Advance past the 250 ms throttle window and let the first timer expire as
  // a no-op (no dirty nodes remain).
  FastForwardBy(base::Milliseconds(300));
  EXPECT_EQ(1, channel_.nodes_updated_count());

  // Second sync fires immediately at t = 300 ms and arms a new 260 ms timer
  // (due at t = 560 ms).
  agent_->AXObjectModified(root, /*subtree=*/false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2, channel_.nodes_updated_count());

  // A third modification 50 ms later (t = 350 ms) must stay throttled relative
  // to the second sync at t = 300 ms, not an earlier timestamp.
  FastForwardBy(base::Milliseconds(50));
  agent_->AXObjectModified(root, /*subtree=*/false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2, channel_.nodes_updated_count());

  // Still throttled 1 ms before the timer from t = 300 ms fires (t = 559 ms).
  FastForwardBy(base::Milliseconds(209));
  EXPECT_EQ(2, channel_.nodes_updated_count());

  // At t = 560 ms the real `DocumentTimer` fires, triggers a visual update,
  // and delivers the pending dirty node without any manual callback.
  FastForwardBy(base::Milliseconds(1));
  EXPECT_EQ(3, channel_.nodes_updated_count());

  // No further timers or animations should spin once dirty nodes are drained.
  const int animations_after_flush = chrome_client_->schedule_animation_count();
  FastForwardBy(base::Seconds(1));
  EXPECT_EQ(3, channel_.nodes_updated_count());
  EXPECT_EQ(animations_after_flush, chrome_client_->schedule_animation_count());
}

TEST_F(InspectorAccessibilityAgentMockTimeTest,
       CleanCallbackDoesNotThrottleImmediateDirtyUpdate) {
  AXObject* root =
      SetUpEnabledAgent(R"HTML(<button id="btn">Click</button>)HTML");
  ASSERT_TRUE(root);

  // A clean lifecycle callback sends no notification and must not consume the
  // throttle timestamp for a subsequent dirty update.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(0, channel_.nodes_updated_count());

  FastForwardBy(base::Milliseconds(50));
  agent_->AXObjectModified(root, /*subtree=*/false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1, channel_.nodes_updated_count());

  FastForwardBy(base::Seconds(1));
  EXPECT_EQ(1, channel_.nodes_updated_count());
}

TEST_F(InspectorAccessibilityAgentMockTimeTest,
       ThrottledUpdateFlushesWhenOverlappingTimerExpiresEarly) {
  AXObject* root =
      SetUpEnabledAgent(R"HTML(<button id="btn">Click</button>)HTML");
  ASSERT_TRUE(root);

  // t = 0 ms: first modification arms the 260 ms `DocumentTimer` (due at
  // t = 260 ms), and the lifecycle flushes sync #1 (`last_sync_times_ = 0`).
  agent_->AXObjectModified(root, /*subtree=*/false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1, channel_.nodes_updated_count());

  // t = 255 ms: past the 250 ms throttle window while the original timer still
  // has 5 ms remaining. Lifecycle flushes sync #2 (`last_sync_times_ = 255`).
  FastForwardBy(base::Milliseconds(255));
  agent_->AXObjectModified(root, /*subtree=*/false);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2, channel_.nodes_updated_count());

  // t = 258 ms: a third modification arrives while the original timer is still
  // active (2 ms remaining), so `AXObjectModified` does not restart it.
  FastForwardBy(base::Milliseconds(3));
  agent_->AXObjectModified(root, /*subtree=*/false);

  // t = 260 ms: the original timer fires and triggers a lifecycle update, but
  // only 5 ms have elapsed since sync #2. The update must stay suppressed AND
  // re-arm the 260 ms timer (due at t = 520 ms).
  FastForwardBy(base::Milliseconds(2));
  EXPECT_EQ(2, channel_.nodes_updated_count());

  // t = 519 ms: still suppressed 1 ms before the rescheduled timer fires.
  FastForwardBy(base::Milliseconds(259));
  EXPECT_EQ(2, channel_.nodes_updated_count());

  // t = 520 ms: the rescheduled timer fires with no new mutations and delivers
  // the previously throttled dirty node.
  FastForwardBy(base::Milliseconds(1));
  EXPECT_EQ(3, channel_.nodes_updated_count());

  // No further timers or animations should spin after the flush.
  const int animations_after_flush = chrome_client_->schedule_animation_count();
  FastForwardBy(base::Seconds(1));
  EXPECT_EQ(3, channel_.nodes_updated_count());
  EXPECT_EQ(animations_after_flush, chrome_client_->schedule_animation_count());
}

}  // namespace blink
