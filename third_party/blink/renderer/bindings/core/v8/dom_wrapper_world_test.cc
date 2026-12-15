// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"

#include <memory>
#include <utility>

#include "base/task/single_thread_task_runner.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_isolated_world_info.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_document.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_initializer.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_node.h"
#include "third_party/blink/renderer/core/workers/worker_backing_thread.h"
#include "third_party/blink/renderer/core/workers/worker_backing_thread_startup_data.h"
#include "third_party/blink/renderer/platform/bindings/v8_per_isolate_data.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"

namespace blink {
namespace {

// Collects the worlds present and the last used isolated world id.
std::pair<Persistent<GCedHeapVector<Member<DOMWrapperWorld>>>, int32_t>
CollectInitialWorlds(v8::Isolate* isolate) {
  int32_t used_isolated_world_id = DOMWrapperWorld::kMainWorldId;
  HeapVector<Member<DOMWrapperWorld>> initial_worlds;
  DOMWrapperWorld::AllWorldsInIsolate(isolate, initial_worlds);
  for (const auto& world : initial_worlds) {
    if (world->IsIsolatedWorld()) {
      used_isolated_world_id =
          std::max(used_isolated_world_id, world->GetWorldId());
    }
  }
  return {MakeGarbageCollected<GCedHeapVector<Member<DOMWrapperWorld>>>(
              std::move(initial_worlds)),
          used_isolated_world_id};
}

auto NumberOfWorlds(v8::Isolate* isolate) {
  HeapVector<Member<DOMWrapperWorld>> worlds;
  DOMWrapperWorld::AllWorldsInIsolate(isolate, worlds);
  const auto num_worlds = worlds.size();
  worlds.clear();
  return num_worlds;
}

}  // namespace

TEST(DOMWrapperWorldTest, MainWorld) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  DOMWrapperWorld& main_world = DOMWrapperWorld::MainWorld(isolate);
  EXPECT_TRUE(main_world.IsMainWorld());
  EXPECT_EQ(main_world.GetWorldId(), DOMWrapperWorld::kMainWorldId);

  // Main world pointer should be normalized to nullptr in
  // ResourceLoaderOptions.
  ResourceLoaderOptions options_main(&main_world);
  EXPECT_EQ(options_main.WorldForCsp(), nullptr);
  ResourceLoaderOptions options_null(nullptr);
  EXPECT_EQ(options_null.WorldForCsp(), nullptr);
}

TEST(DOMWrapperWorldTest, IsolatedWorlds) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();

  const auto [initial_worlds, used_isolated_world_id] =
      CollectInitialWorlds(isolate);
  ASSERT_TRUE(DOMWrapperWorld::IsIsolatedWorldId(used_isolated_world_id + 1));

  const auto* isolated_world1 =
      DOMWrapperWorld::EnsureIsolatedWorld(isolate, used_isolated_world_id + 1);
  const auto* isolated_world2 =
      DOMWrapperWorld::EnsureIsolatedWorld(isolate, used_isolated_world_id + 2);
  EXPECT_TRUE(isolated_world1->IsIsolatedWorld());
  EXPECT_TRUE(isolated_world2->IsIsolatedWorld());

  // Isolated world pointer should be preserved in ResourceLoaderOptions.
  ResourceLoaderOptions options_isolated(isolated_world1);
  EXPECT_EQ(options_isolated.WorldForCsp(), isolated_world1);

  EXPECT_TRUE(DOMWrapperWorld::NonMainWorldsExistInMainThread());

  EXPECT_EQ(NumberOfWorlds(isolate), initial_worlds->size() + 2);
  // Remove temporary worlds via stackless GC.
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
  EXPECT_EQ(NumberOfWorlds(isolate), initial_worlds->size());
}

TEST(DOMWrapperWorldTest, ExplicitDispose) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();

  const auto [initial_worlds, used_isolated_world_id] =
      CollectInitialWorlds(isolate);
  ASSERT_TRUE(DOMWrapperWorld::IsIsolatedWorldId(used_isolated_world_id + 1));

  auto* worker_world1 = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kWorkerOrWorklet);
  auto* worker_world2 = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kWorkerOrWorklet);
  auto* worker_world3 = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kWorkerOrWorklet);
  EXPECT_TRUE(worker_world1->IsWorkerOrWorkletWorld());
  EXPECT_TRUE(worker_world2->IsWorkerOrWorkletWorld());
  EXPECT_TRUE(worker_world3->IsWorkerOrWorkletWorld());
  HashSet<int32_t> worker_world_ids;
  EXPECT_TRUE(
      worker_world_ids.insert(worker_world1->GetWorldId()).is_new_entry);
  EXPECT_TRUE(
      worker_world_ids.insert(worker_world2->GetWorldId()).is_new_entry);
  EXPECT_TRUE(
      worker_world_ids.insert(worker_world3->GetWorldId()).is_new_entry);
  EXPECT_TRUE(DOMWrapperWorld::NonMainWorldsExistInMainThread());

  EXPECT_EQ(NumberOfWorlds(isolate), initial_worlds->size() + 3);
  // Explicitly disposing worlds will clear internal state but not remove them.
  worker_world1->Dispose();
  worker_world2->Dispose();
  worker_world3->Dispose();
  EXPECT_EQ(NumberOfWorlds(isolate), initial_worlds->size() + 3);
  // GC will remove the worlds.
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
  EXPECT_EQ(NumberOfWorlds(isolate), initial_worlds->size());
}

// A restricted world stays restricted: setting its info again without the
// restriction doesn't lift it. Only tests can, so that they can reuse the
// world.
TEST(DOMWrapperWorldTest, RestrictedIsolatedWorldStaysRestricted) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();

  const auto [initial_worlds, used_isolated_world_id] =
      CollectInitialWorlds(isolate);
  const int32_t world_id = used_isolated_world_id + 1;
  ASSERT_TRUE(DOMWrapperWorld::IsIsolatedWorldId(world_id));
  ASSERT_LT(world_id, DOMWrapperWorld::kDOMWrapperWorldEmbedderWorldIdLimit);
  const auto* world = DOMWrapperWorld::EnsureIsolatedWorld(isolate, world_id);
  EXPECT_FALSE(world->IsRestrictedIsolatedWorld());

  WebIsolatedWorldInfo info;
  info.is_restricted = true;
  SetIsolatedWorldInfo(world_id, info);
  EXPECT_TRUE(world->IsRestrictedIsolatedWorld());

  info.is_restricted = false;
  SetIsolatedWorldInfo(world_id, info);
  EXPECT_TRUE(world->IsRestrictedIsolatedWorld());

  ClearIsolatedWorldRestrictionForTesting(world_id);
  EXPECT_FALSE(world->IsRestrictedIsolatedWorld());
}

namespace {

void WorkerThreadFunc(
    WorkerBackingThread* thread,
    scoped_refptr<base::SingleThreadTaskRunner> main_thread_task_runner,
    CrossThreadOnceClosure quit_closure) {
  thread->InitializeOnBackingThread(
      WorkerBackingThreadStartupData::CreateDefault());

  v8::Isolate* isolate = thread->GetIsolate();
  // Worlds on the main thread should not be visible from the worker thread.
  HeapVector<Member<DOMWrapperWorld>> initial_worlds;
  DOMWrapperWorld::AllWorldsInIsolate(isolate, initial_worlds);
  EXPECT_TRUE(initial_worlds.empty());

  // Create worlds on the worker thread and verify them.
  auto* worker_world1 = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kWorkerOrWorklet);
  auto* worker_world2 = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kWorkerOrWorklet);
  EXPECT_EQ(NumberOfWorlds(isolate), initial_worlds.size() + 2);

  // Dispose of remaining worlds.
  worker_world1->Dispose();
  worker_world2->Dispose();

  thread->ShutdownOnBackingThread();
  PostCrossThreadTask(*main_thread_task_runner, FROM_HERE,
                      CrossThreadBindOnce(std::move(quit_closure)));
}

}  // namespace

TEST(DOMWrapperWorldTest, NonMainThreadWorlds) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();

  const auto [initial_worlds, used_isolated_world_id] =
      CollectInitialWorlds(isolate);
  ASSERT_TRUE(DOMWrapperWorld::IsIsolatedWorldId(used_isolated_world_id + 1));

  base::RunLoop loop;
  // Start a worker thread and create worlds on that.
  std::unique_ptr<WorkerBackingThread> thread =
      std::make_unique<WorkerBackingThread>(
          ThreadCreationParams(ThreadType::kTestThread)
              .SetThreadNameForTest("DOMWrapperWorld test thread"));
  scoped_refptr<base::SingleThreadTaskRunner> main_thread_task_runner =
      blink::scheduler::GetSingleThreadTaskRunnerForTesting();
  PostCrossThreadTask(
      *thread->BackingThread().GetTaskRunner(), FROM_HERE,
      CrossThreadBindOnce(&WorkerThreadFunc,
                          CrossThreadUnretained(thread.get()),
                          std::move(main_thread_task_runner),
                          CrossThreadOnceClosure(loop.QuitClosure())));
  loop.Run();

  // Worlds on the worker thread should not be visible from the main thread.
  EXPECT_EQ(NumberOfWorlds(isolate), initial_worlds->size());
}

// An inspector sandbox world accepts wrappers of one type only.
TEST(DOMWrapperWorldTest, InspectorSandboxWorldAcceptsOneWrapperType) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  const WrapperTypeInfo* allowed_type = V8Node::GetWrapperTypeInfo();
  const WrapperTypeInfo* other_type = V8Document::GetWrapperTypeInfo();

  auto* sandbox_world = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kInspectorSandbox);
  ASSERT_TRUE(sandbox_world);
  EXPECT_TRUE(sandbox_world->IsInspectorSandboxWorld());
  EXPECT_FALSE(sandbox_world->IsIsolatedWorld());
  EXPECT_FALSE(sandbox_world->IsMainWorld());
  EXPECT_FALSE(DOMWrapperWorld::IsIsolatedWorldId(sandbox_world->GetWorldId()));

  // The world accepts no wrapper before the owner sets the type.
  EXPECT_FALSE(sandbox_world->CanCreateWrapperOfType(allowed_type));
  EXPECT_FALSE(sandbox_world->CanCreateWrapperOfType(other_type));
  EXPECT_FALSE(sandbox_world->CanCreateWrapperOfType(nullptr));

  sandbox_world->SetSoleWrapperTypeForSandboxWorld(allowed_type);
  EXPECT_TRUE(sandbox_world->CanCreateWrapperOfType(allowed_type));
  EXPECT_FALSE(sandbox_world->CanCreateWrapperOfType(other_type));
  EXPECT_FALSE(sandbox_world->CanCreateWrapperOfType(nullptr));

  // The restriction does not apply to a different world.
  DOMWrapperWorld& main_world = DOMWrapperWorld::MainWorld(isolate);
  EXPECT_FALSE(main_world.IsInspectorSandboxWorld());
  EXPECT_TRUE(main_world.CanCreateWrapperOfType(allowed_type));
  EXPECT_TRUE(main_world.CanCreateWrapperOfType(other_type));
  auto* worker_world = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kWorkerOrWorklet);
  ASSERT_TRUE(worker_world);
  EXPECT_FALSE(worker_world->IsInspectorSandboxWorld());
  EXPECT_TRUE(worker_world->CanCreateWrapperOfType(other_type));

  sandbox_world->Dispose();
  worker_world->Dispose();
}

}  // namespace blink
