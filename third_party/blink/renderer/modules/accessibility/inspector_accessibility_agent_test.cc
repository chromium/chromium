// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/accessibility/inspector_accessibility_agent.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_aria_notification_options.h"
#include "third_party/blink/renderer/core/accessibility/ax_context.h"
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
#include "third_party/blink/renderer/modules/accessibility/aria_notification.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/accessibility/ax_mode.h"

namespace blink {

namespace {

using AXNodeArray = protocol::Array<protocol::Accessibility::AXNode>;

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

class RecordingQueryCallback final : public QueryAXTreeCallback {
 public:
  explicit RecordingQueryCallback(std::unique_ptr<AXNodeArray>* nodes_out)
      : nodes_out_(nodes_out) {}

  void sendSuccess(std::unique_ptr<AXNodeArray> nodes) override {
    *nodes_out_ = std::move(nodes);
  }
  void sendFailure(const protocol::DispatchResponse& response) override {
    ADD_FAILURE() << "queryAXTree failed: " << response.Message();
  }
  void fallThrough() override { ADD_FAILURE() << "Unexpected fallThrough"; }

 private:
  raw_ptr<std::unique_ptr<AXNodeArray>> nodes_out_;
};

}  // namespace

class InspectorAccessibilityAgentTest : public PageTestBase {
 protected:
  void TearDown() override {
    DisposeAgent();
    PageTestBase::TearDown();
  }

  InspectorAccessibilityAgent& EnsureAgent() {
    if (!agent_) {
      auto* inspected_frames =
          MakeGarbageCollected<InspectedFrames>(GetDocument().GetFrame());
      agent_ = MakeGarbageCollected<InspectorAccessibilityAgent>(
          inspected_frames,
          MakeGarbageCollected<InspectorDOMAgent>(
              GetDocument().GetExecutionContext()->GetIsolate(),
              inspected_frames));
    }
    return *agent_;
  }

  void DisposeAgent() {
    if (agent_) {
      agent_->Dispose();
      agent_ = nullptr;
    }
  }

  std::unique_ptr<AXNodeArray> GetFullAXTree() {
    std::unique_ptr<AXNodeArray> nodes;
    EXPECT_TRUE(EnsureAgent()
                    .getFullAXTree(std::nullopt, std::nullopt, &nodes)
                    .IsSuccess());
    EXPECT_TRUE(nodes);
    return nodes;
  }

  // Returns the string value of `property_name` on the AXNode for
  // `#element_id`, or a null `String` if the node or string property is absent.
  String FindStringProperty(const AXNodeArray& nodes,
                            const char* element_id,
                            const StringView& property_name) {
    Element* element = GetElementById(element_id);
    if (!element) {
      ADD_FAILURE() << "No Element for #" << element_id;
      return String();
    }
    const int backend_node_id = IdentifiersFactory::IntIdForNode(element);
    for (const std::unique_ptr<protocol::Accessibility::AXNode>& node : nodes) {
      if (node->getBackendDOMNodeId(0) != backend_node_id) {
        continue;
      }
      protocol::Array<protocol::Accessibility::AXProperty>* props =
          node->getProperties(nullptr);
      if (!props) {
        return String();
      }
      for (const std::unique_ptr<protocol::Accessibility::AXProperty>& prop :
           *props) {
        if (prop->getName() != property_name) {
          continue;
        }
        protocol::Accessibility::AXValue* ax_value = prop->getValue();
        protocol::Value* raw_value =
            ax_value ? ax_value->getValue(nullptr) : nullptr;
        String property_value;
        if (raw_value && raw_value->asString(&property_value)) {
          return property_value;
        }
      }
      return String();
    }
    ADD_FAILURE() << "No AXNode for #" << element_id;
    return String();
  }

  std::unique_ptr<AXNodeArray> QueryAXTree(
      std::optional<String> accessible_name,
      std::optional<String> role) {
    std::unique_ptr<AXNodeArray> result;
    EnsureAgent().queryAXTree(
        std::nullopt, IdentifiersFactory::IntIdForNode(&GetDocument()),
        std::nullopt, std::move(accessible_name), std::move(role),
        std::make_unique<RecordingQueryCallback>(&result));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(result);
    return result;
  }

 private:
  Persistent<InspectorAccessibilityAgent> agent_;
};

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
                 session_state_.get(), V8SessionHolder());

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
  ASSERT_TRUE(GetFullAXTree());
  ASSERT_TRUE(GetDocument().ExistingAXObjectCache());

  DisposeAgent();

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

  std::unique_ptr<AXNodeArray> nodes = GetFullAXTree();
  ASSERT_TRUE(nodes);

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
}

TEST_F(InspectorAccessibilityAgentTest,
       QueryAXTreeMatchesRoleNameIgnoredAndInlineTextBoxes) {
  SetBodyInnerHTML(R"HTML(
    <button id="btn">Submit Order</button>
    <button id="other">Cancel</button>
    <button id="empty-label" aria-label=""></button>
    <div aria-hidden="true">
      <button id="ignored-btn">Hidden Action</button>
    </div>
    <p id="wrapped" style="width: 1px; font-family: monospace;">alpha beta</p>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto HasBackendId = [](const AXNodeArray& nodes, int backend_id) {
    return std::ranges::any_of(nodes, [backend_id](const auto& node) {
      return node->getBackendDOMNodeId(0) == backend_id;
    });
  };

  auto CountRole = [](const AXNodeArray& nodes,
                      const StringView& expected_role) {
    int count = 0;
    for (const auto& node : nodes) {
      if (protocol::Accessibility::AXValue* role_val = node->getRole(nullptr)) {
        String role_str;
        if (role_val->getValue()->asString(&role_str) &&
            role_str == expected_role) {
          ++count;
        }
      }
    }
    return count;
  };

  const int btn_id = IdentifiersFactory::IntIdForNode(GetElementById("btn"));
  const int empty_btn_id =
      IdentifiersFactory::IntIdForNode(GetElementById("empty-label"));
  const int ignored_btn_id =
      IdentifiersFactory::IntIdForNode(GetElementById("ignored-btn"));

  // Role + name match finds only the target button.
  auto role_and_name = QueryAXTree(String("Submit Order"), String("button"));
  ASSERT_TRUE(role_and_name);
  EXPECT_EQ(1u, role_and_name->size());
  EXPECT_TRUE(HasBackendId(*role_and_name, btn_id));

  // On Android (`REDUCE_AX_INLINE_TEXTBOXES`), inline text boxes are populated
  // on demand rather than automatically when the tree is first built. Load
  // them explicitly so the inline text box assertions below run on all
  // platforms.
  auto* cache = To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_TRUE(cache);
  cache->Root()->LoadInlineTextBoxes();

  // Role-only match finds all 4 buttons (including empty-label and ignored).
  auto role_only = QueryAXTree(std::nullopt, String("button"));
  ASSERT_TRUE(role_only);
  EXPECT_EQ(4u, role_only->size());
  EXPECT_TRUE(HasBackendId(*role_only, btn_id));
  EXPECT_TRUE(HasBackendId(*role_only, empty_btn_id));
  EXPECT_TRUE(HasBackendId(*role_only, ignored_btn_id));

  // Name-only match finds button + StaticText, but NOT the only-child
  // InlineTextBox whose serialized name is omitted.
  auto name_only = QueryAXTree(String("Submit Order"), std::nullopt);
  ASSERT_TRUE(name_only);
  EXPECT_EQ(2u, name_only->size());
  EXPECT_EQ(1, CountRole(*name_only, "button"));
  EXPECT_EQ(1, CountRole(*name_only, "StaticText"));
  EXPECT_EQ(0, CountRole(*name_only, "InlineTextBox"));

  // Ignored nodes (both the focusable button and its non-focusable StaticText
  // child inside `aria-hidden="true"`) still match via `ComputedName()`.
  auto ignored_match = QueryAXTree(String("Hidden Action"), std::nullopt);
  ASSERT_TRUE(ignored_match);
  EXPECT_EQ(2u, ignored_match->size());
  EXPECT_TRUE(HasBackendId(*ignored_match, ignored_btn_id));
  EXPECT_EQ(1, CountRole(*ignored_match, "button"));
  EXPECT_EQ(1, CountRole(*ignored_match, "StaticText"));
  for (const auto& node : *ignored_match) {
    EXPECT_TRUE(node->getIgnored());
  }

  // Empty name matches `aria-label=""` and only-child InlineTextBoxes.
  auto empty_name = QueryAXTree(String(""), std::nullopt);
  ASSERT_TRUE(empty_name);
  EXPECT_TRUE(HasBackendId(*empty_name, empty_btn_id));
  EXPECT_EQ(2, CountRole(*empty_name, "InlineTextBox"));

  // Multi-line wrapped text creates sibling InlineTextBoxes whose serialized
  // names are NOT omitted, so querying a single wrapped line matches one.
  auto wrapped_line = QueryAXTree(String("beta"), String("InlineTextBox"));
  ASSERT_TRUE(wrapped_line);
  EXPECT_EQ(1u, wrapped_line->size());

  // Non-matching role + name returns empty.
  auto non_matching = QueryAXTree(String("Submit Order"), String("checkbox"));
  ASSERT_TRUE(non_matching);
  EXPECT_EQ(0u, non_matching->size());
}

TEST_F(InspectorAccessibilityAgentTest,
       QueryAXTreeDoesNotConsumeNonMatchingAriaNotifications) {
  ScopedAriaNotifyForTest scoped_aria_notify(true);
  SetBodyInnerHTML(R"HTML(
    <p id="status">Notice</p>
    <button id="btn">Submit</button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  auto* cache = To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_TRUE(cache);
  cache->UpdateAXForAllDocuments();

  Element* status = GetElementById("status");
  ASSERT_TRUE(status);
  status->ariaNotify("pending announcement", AriaNotificationOptions::Create());
  UpdateAllLifecyclePhasesForTest();

  auto result = QueryAXTree(std::nullopt, String("button"));
  ASSERT_TRUE(result);
  EXPECT_EQ(1u, result->size());

  AXObject* ax_status = cache->Get(status);
  ASSERT_TRUE(ax_status);
  EXPECT_EQ(1u, cache->RetrieveAriaNotifications(ax_status).Size());
}

// String attributes decoded from `AXNodeData` must preserve non-ASCII UTF-8
// rather than reinterpreting UTF-8 bytes as Latin-1.
TEST_F(InspectorAccessibilityAgentTest, StringPropertiesDecodeUtf8) {
  SetBodyInnerHTML(R"HTML(
    <section id="rd" aria-label="Slide" aria-roledescription="caf&#233;">
      Slide
    </section>
    <button id="ks" aria-keyshortcuts="Alt+&#233;">Shortcut</button>
    <input id="spin" type="text" role="spinbutton" value="50&#176;C"
           aria-label="Temp">
    <div id="empty-slider" role="slider" aria-label="Empty"></div>
  )HTML");

  std::unique_ptr<AXNodeArray> nodes = GetFullAXTree();
  ASSERT_TRUE(nodes);

  EXPECT_EQ(String::FromUtf8("caf\xC3\xA9"),
            FindStringProperty(*nodes, "rd", "roledescription"));
  EXPECT_EQ(String::FromUtf8("Alt+\xC3\xA9"),
            FindStringProperty(*nodes, "ks", "keyshortcuts"));
  EXPECT_EQ(String::FromUtf8("50\xC2\xB0"
                             "C"),
            FindStringProperty(*nodes, "spin", "valuetext"));
  const String empty_valuetext =
      FindStringProperty(*nodes, "empty-slider", "valuetext");
  EXPECT_FALSE(empty_valuetext.IsNull());
  EXPECT_EQ("", empty_valuetext);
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
