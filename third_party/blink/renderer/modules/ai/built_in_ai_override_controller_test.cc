// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/built_in_ai_override_controller.h"

#include <memory>
#include <utility>

#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/devtools_agent.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/inspector_session_state.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/core/inspector/v8_session_holder.h"
#include "third_party/blink/renderer/core/workers/worker_backing_thread.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/core/workers/worker_thread.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/modules/ai/inspector_built_in_ai_agent.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/scheduler/public/non_main_thread.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"

namespace blink {
namespace {

class NullFrontendChannel final : public protocol::FrontendChannel {
 public:
  // protocol::FrontendChannel:
  void SendProtocolResponse(int /*call_id*/,
                            std::unique_ptr<protocol::Serializable>) override {}
  void SendProtocolNotification(
      std::unique_ptr<protocol::Serializable>) override {}
  void FlushProtocolNotifications() override {}
};

class ScopedBuiltInAIAgent {
 public:
  explicit ScopedBuiltInAIAgent(
      LocalFrame* frame,
      mojom::blink::DevToolsSessionStatePtr reattach_state = nullptr)
      : ScopedBuiltInAIAgent(MakeGarbageCollected<InspectedFrames>(frame),
                             nullptr,
                             std::move(reattach_state)) {}
  explicit ScopedBuiltInAIAgent(
      WorkerGlobalScope* worker,
      mojom::blink::DevToolsSessionStatePtr reattach_state = nullptr)
      : ScopedBuiltInAIAgent(nullptr, worker, std::move(reattach_state)) {}
  ~ScopedBuiltInAIAgent() { agent_->Dispose(); }
  InspectorBuiltInAIAgent* operator->() { return agent_.Get(); }

  mojom::blink::DevToolsSessionStatePtr TakeStateForReattach() {
    auto state = mojom::blink::DevToolsSessionState::New();
    state->renderer_originating_session_state =
        mojom::blink::RendererOriginatingSessionState::New();
    if (mojom::blink::RendererOriginatingSessionStatePtr updates =
            session_state_.TakeUpdates()) {
      for (auto& entry : updates->entries) {
        if (entry.value.has_value()) {
          state->renderer_originating_session_state->entries.Set(
              entry.key, std::move(entry.value));
        }
      }
    }
    return state;
  }

 private:
  ScopedBuiltInAIAgent(InspectedFrames* inspected_frames,
                       WorkerGlobalScope* worker,
                       mojom::blink::DevToolsSessionStatePtr reattach_state)
      : session_state_(std::move(reattach_state)),
        dispatcher_(&frontend_channel_),
        agent_(MakeGarbageCollected<InspectorBuiltInAIAgent>(inspected_frames,
                                                             worker)) {
    agent_->Init(nullptr, &dispatcher_, &session_state_, V8SessionHolder());
  }
  NullFrontendChannel frontend_channel_;
  InspectorSessionState session_state_;
  protocol::UberDispatcher dispatcher_;
  Persistent<InspectorBuiltInAIAgent> agent_;
};

TEST(BuiltInAIOverrideControllerTest, EnableDisableAndTargetIsolation) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope1;
  V8TestingScope scope2;
  ScopedBuiltInAIAgent agent1(&scope1.GetFrame());
  ScopedBuiltInAIAgent agent2(&scope1.GetFrame());

  // disable() before enable() must not allocate a controller.
  ASSERT_TRUE(agent1->disable().IsSuccess());
  EXPECT_FALSE(
      BuiltInAIOverrideController::FromIfExists(scope1.GetExecutionContext()));

  ASSERT_TRUE(agent1->enable().IsSuccess());
  auto* controller1 =
      BuiltInAIOverrideController::FromIfExists(scope1.GetExecutionContext());
  ASSERT_TRUE(controller1);
  EXPECT_TRUE(controller1->IsEnabled());
  EXPECT_FALSE(
      BuiltInAIOverrideController::FromIfExists(scope2.GetExecutionContext()));

  // A second unenabled session detaching must not disable the first session.
  ASSERT_TRUE(agent2->disable().IsSuccess());
  EXPECT_TRUE(controller1->IsEnabled());

  // Both sessions enabled: controller stays enabled until both disable.
  ASSERT_TRUE(agent2->enable().IsSuccess());
  ASSERT_TRUE(agent1->disable().IsSuccess());
  EXPECT_TRUE(controller1->IsEnabled());
  ASSERT_TRUE(agent2->disable().IsSuccess());
  EXPECT_FALSE(controller1->IsEnabled());
}

// Verifies that repeated enable() calls on one session only register once.
TEST(BuiltInAIOverrideControllerTest, EnableIsIdempotent) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScopedBuiltInAIAgent agent(&scope.GetFrame());

  ASSERT_TRUE(agent->enable().IsSuccess());
  ASSERT_TRUE(agent->enable().IsSuccess());
  BuiltInAIOverrideController* controller =
      BuiltInAIOverrideController::FromIfExists(scope.GetExecutionContext());
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->IsEnabled());

  ASSERT_TRUE(agent->disable().IsSuccess());
  EXPECT_FALSE(controller->IsEnabled());
}

// Verifies that disposing an enabled agent without calling disable() first
// unregisters the session and disables the controller.
TEST(BuiltInAIOverrideControllerTest, DisposeDisablesActiveSession) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  BuiltInAIOverrideController* controller = nullptr;
  {
    ScopedBuiltInAIAgent agent(&scope.GetFrame());
    ASSERT_TRUE(agent->enable().IsSuccess());
    controller =
        BuiltInAIOverrideController::FromIfExists(scope.GetExecutionContext());
    ASSERT_TRUE(controller);
    EXPECT_TRUE(controller->IsEnabled());
  }
  EXPECT_FALSE(controller->IsEnabled());
}

// Verifies Restore() for both disabled and enabled session states, and that
// enable() after Restore() does not register a duplicate session.
TEST(BuiltInAIOverrideControllerTest, RestoreEnabledAndDisabledState) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  // Restoring a disabled state leaves the controller unallocated.
  {
    ScopedBuiltInAIAgent agent(&scope.GetFrame());
    agent->Restore();
    EXPECT_FALSE(
        BuiltInAIOverrideController::FromIfExists(scope.GetExecutionContext()));
  }

  // Capture enabled session state from one target and restore it on a new one.
  mojom::blink::DevToolsSessionStatePtr enabled_state;
  {
    ScopedBuiltInAIAgent agent(&scope.GetFrame());
    ASSERT_TRUE(agent->enable().IsSuccess());
    enabled_state = agent.TakeStateForReattach();
  }

  V8TestingScope restored_scope;
  ScopedBuiltInAIAgent restored(&restored_scope.GetFrame(),
                                std::move(enabled_state));
  restored->Restore();
  BuiltInAIOverrideController* controller =
      BuiltInAIOverrideController::FromIfExists(
          restored_scope.GetExecutionContext());
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->IsEnabled());

  // enable() after Restore() must not register a duplicate session.
  ASSERT_TRUE(restored->enable().IsSuccess());
  ASSERT_TRUE(restored->disable().IsSuccess());
  EXPECT_FALSE(controller->IsEnabled());
}

// Verifies BuiltInAIOverrideController::From, FromIfExists, and agent
// enable/disable lifecycle on a WorkerGlobalScope target.
TEST(BuiltInAIOverrideControllerTest, WorkerTargetEnableAndDisable) {
  test::TaskEnvironment task_environment;
  MockWorkerReportingProxy proxy;
  EXPECT_CALL(proxy,
              DidEvaluateTopLevelScriptMock(/*success=*/true, testing::_));
  WorkerThreadForTest worker_thread(proxy);
  const KURL worker_url("https://example.com/worker.js");
  scoped_refptr<SecurityOrigin> worker_origin =
      SecurityOrigin::Create(worker_url);
  worker_thread.StartWithSourceCode(worker_origin.get(),
                                    "/* no worker script */", worker_url);
  proxy.WaitUntilDidEvaluateTopLevelScript();

  scoped_refptr<base::SingleThreadTaskRunner> worker_task_runner =
      worker_thread.GetWorkerBackingThread().BackingThread().GetTaskRunner();
  PostCrossThreadTask(
      *worker_task_runner, FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThread* thread) {
            auto* worker = DynamicTo<WorkerGlobalScope>(thread->GlobalScope());
            ASSERT_TRUE(worker);
            EXPECT_FALSE(BuiltInAIOverrideController::FromIfExists(worker));
            ScopedBuiltInAIAgent agent(worker);
            ASSERT_TRUE(agent->enable().IsSuccess());
            BuiltInAIOverrideController* controller =
                BuiltInAIOverrideController::FromIfExists(worker);
            ASSERT_TRUE(controller);
            EXPECT_EQ(controller, &BuiltInAIOverrideController::From(*worker));
            EXPECT_TRUE(controller->IsEnabled());
            ASSERT_TRUE(agent->disable().IsSuccess());
            EXPECT_FALSE(controller->IsEnabled());
          },
          CrossThreadUnretained(&worker_thread)));

  base::WaitableEvent done;
  PostCrossThreadTask(*worker_task_runner, FROM_HERE,
                      CrossThreadBindOnce(&base::WaitableEvent::Signal,
                                          CrossThreadUnretained(&done)));
  done.Wait();

  worker_thread.Terminate();
  worker_thread.WaitForShutdownForTesting();
}

}  // namespace
}  // namespace blink
