// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediasource/media_source.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/gtest_util.h"
#include "base/test/test_future.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/worker_or_worklet_script_controller.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/html/media/media_source_attachment.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_test.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/modules/mediasource/handle_attachment_provider.h"
#include "third_party/blink/renderer/modules/mediasource/media_source_handle_impl.h"
#include "third_party/blink/renderer/modules/mediasource/url_media_source.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {
namespace {

class MediaSourceDedicatedWorkerTest : public DedicatedWorkerTest {};

TEST(MediaSourceTest, CreateObjectURLSucceedsInWindow) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope(KURL("https://example.test/"));

  MediaSource* media_source = MediaSource::Create(scope.GetExecutionContext());
  ASSERT_NE(media_source, nullptr);

  String url =
      URLMediaSource::createObjectURL(scope.GetScriptState(), media_source);
  EXPECT_FALSE(url.empty());
  EXPECT_TRUE(url.starts_with("blob:https://example.test/"));
}

TEST(MediaSourceTest, CreateRejectsNonWindowOnMainThread) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext null_context;
  EXPECT_CHECK_DEATH(MediaSource::Create(&null_context.GetExecutionContext()));
}

TEST(MediaSourceTest, HandleRejectsMainThreadWindow) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope(KURL("https://example.test/"));

  MediaSource* media_source = MediaSource::Create(scope.GetExecutionContext());
  ASSERT_NE(media_source, nullptr);
  EXPECT_CHECK_DEATH(media_source->handle());
}

// Verifies that URLMediaSource::createObjectURL() returns a null String in a
// non-window, non-dedicated-worker context (modeled by FakeWorkerGlobalScope,
// like a SharedWorker or ServiceWorker) before attempting attachment
// registration.
TEST(MediaSourceTest, CreateObjectURLReturnsEmptyInNonWindowWorker) {
  test::TaskEnvironment task_environment;
  MockWorkerReportingProxy reporting_proxy;
  auto worker_thread = std::make_unique<WorkerThreadForTest>(reporting_proxy);

  scoped_refptr<const SecurityOrigin> security_origin =
      SecurityOrigin::Create(KURL("https://example.test/"));
  const KURL script_url("https://example.test/worker.js");
  worker_thread->StartWithSourceCode(security_origin.get(), "// worker",
                                     script_url);
  reporting_proxy.WaitUntilDidEvaluateTopLevelScript();

  base::test::TestFuture<String> result_future;
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThreadForTest* thread,
             base::OnceCallback<void(String)> callback) {
            auto* global_scope =
                static_cast<FakeWorkerGlobalScope*>(thread->GlobalScope());
            EXPECT_FALSE(global_scope->IsWindow());
            EXPECT_FALSE(global_scope->IsDedicatedWorkerGlobalScope());
            ScriptState* script_state =
                global_scope->ScriptController()->GetScriptState();
            ScriptState::Scope script_scope(script_state);
            // Passing nullptr as the MediaSource verifies the early return for
            // non-window contexts happens before CHECK(source).
            std::move(callback).Run(
                URLMediaSource::createObjectURL(script_state, nullptr));
          },
          CrossThreadUnretained(worker_thread.get()),
          result_future.GetSequenceBoundCallback()));

  // A null String confirms the non-window early-return path was taken.
  EXPECT_TRUE(result_future.Get().IsNull());

  worker_thread->Terminate();
  worker_thread->WaitForShutdownForTesting();
}

// Verifies that MediaSource::Create() enforces IsDedicatedWorkerGlobalScope()
// via CHECK when called off the main thread in a non-dedicated worker context
// (modeled by FakeWorkerGlobalScope).
TEST(MediaSourceTest, CreateRejectsNonDedicatedWorkerOffMainThread) {
  test::TaskEnvironment task_environment;
  EXPECT_CHECK_DEATH_WITH(
      {
        MockWorkerReportingProxy reporting_proxy;
        auto worker_thread =
            std::make_unique<WorkerThreadForTest>(reporting_proxy);
        scoped_refptr<const SecurityOrigin> security_origin =
            SecurityOrigin::Create(KURL("https://example.test/"));
        const KURL script_url("https://example.test/worker.js");
        worker_thread->StartWithSourceCode(security_origin.get(), "// worker",
                                           script_url);
        reporting_proxy.WaitUntilDidEvaluateTopLevelScript();

        base::test::TestFuture<void> done_future;
        PostCrossThreadTask(
            *worker_thread->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
            CrossThreadBindOnce(
                [](WorkerThreadForTest* thread, base::OnceClosure done) {
                  MediaSource::Create(thread->GlobalScope());
                  std::move(done).Run();
                },
                CrossThreadUnretained(worker_thread.get()),
                done_future.GetSequenceBoundCallback()));
        // Wait and shut down cleanly so the death test cannot falsely pass by
        // hitting ~WorkerThread()'s active-thread CHECK if MediaSource::Create
        // does not crash.
        EXPECT_TRUE(done_future.Wait());
        worker_thread->Terminate();
        worker_thread->WaitForShutdownForTesting();
      },
      "IsDedicatedWorkerGlobalScope");
}

// Verifies that creating a MediaSource on a DedicatedWorkerGlobalScope whose
// context was already destroyed skips ExecutionContextLifecycleObserver
// registration and returns an inert handle with no attachment.
TEST_F(MediaSourceDedicatedWorkerTest,
       CreateOnDestroyedDedicatedWorkerReturnsInertHandle) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  bool verified = false;
  RunOnWorkerThread(CrossThreadBindOnce(
      [](bool* out_verified, ExecutionContext* global_scope) {
        ASSERT_TRUE(global_scope->IsDedicatedWorkerGlobalScope());

        // Simulate post-NotifyContextDestroyed() execution (e.g., via a
        // FinalizationRegistry callback after self.close()).
        global_scope->NotifyContextDestroyed();
        ASSERT_TRUE(global_scope->IsContextDestroyed());

        MediaSource* media_source = MediaSource::Create(global_scope);
        ASSERT_NE(media_source, nullptr);
        EXPECT_EQ(media_source->GetExecutionContext(), nullptr);

        MediaSourceHandleImpl* handle = media_source->handle();
        ASSERT_NE(handle, nullptr);
        EXPECT_EQ(handle, media_source->handle());
        EXPECT_FALSE(handle->GetInternalBlobURL().empty());

        scoped_refptr<HandleAttachmentProvider> provider =
            handle->TakeAttachmentProvider();
        ASSERT_NE(provider, nullptr);
        EXPECT_EQ(provider->TakeAttachment(), nullptr);

        *out_verified = true;
      },
      CrossThreadUnretained(&verified)));

  EXPECT_TRUE(verified);
}

// Verifies that accessing `.handle` for the first time after a
// DedicatedWorkerGlobalScope's context has been destroyed returns an inert
// handle rather than constructing a CrossThreadMediaSourceAttachment.
TEST_F(MediaSourceDedicatedWorkerTest,
       HandleAfterDedicatedWorkerContextDestroyedReturnsInertHandle) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  bool verified = false;
  RunOnWorkerThread(CrossThreadBindOnce(
      [](bool* out_verified, ExecutionContext* global_scope) {
        ASSERT_TRUE(global_scope->IsDedicatedWorkerGlobalScope());

        // Create MediaSource while context is alive, without accessing
        // `.handle` until after NotifyContextDestroyed().
        MediaSource* media_source = MediaSource::Create(global_scope);
        ASSERT_NE(media_source, nullptr);

        global_scope->NotifyContextDestroyed();
        EXPECT_EQ(media_source->GetExecutionContext(), nullptr);

        MediaSourceHandleImpl* handle = media_source->handle();
        ASSERT_NE(handle, nullptr);
        EXPECT_FALSE(handle->GetInternalBlobURL().empty());

        scoped_refptr<HandleAttachmentProvider> provider =
            handle->TakeAttachmentProvider();
        ASSERT_NE(provider, nullptr);
        EXPECT_EQ(provider->TakeAttachment(), nullptr);

        *out_verified = true;
      },
      CrossThreadUnretained(&verified)));

  EXPECT_TRUE(verified);
}

TEST(MediaSourceTest, CreateOnDestroyedWindowDoesNotAttachOrRegisterObserver) {
  test::TaskEnvironment task_environment;
  V8TestingScope live_scope(KURL("https://example.test/"));

  Persistent<LocalDOMWindow> destroyed_window;
  {
    auto page_holder = std::make_unique<DummyPageHolder>();
    destroyed_window = page_holder->GetFrame().DomWindow();
  }
  ASSERT_TRUE(destroyed_window->IsContextDestroyed());

  MediaSource* media_source = MediaSource::Create(destroyed_window.Get());
  ASSERT_NE(media_source, nullptr);
  EXPECT_EQ(media_source->GetExecutionContext(), nullptr);

  // Even if a live window creates an object URL for a MediaSource constructed
  // on a destroyed window, attachment must be rejected.
  String url = URLMediaSource::createObjectURL(live_scope.GetScriptState(),
                                               media_source);
  ASSERT_FALSE(url.empty());
  scoped_refptr<MediaSourceAttachment> attachment =
      MediaSourceAttachment::LookupMediaSource(url);
  ASSERT_NE(attachment, nullptr);
  auto* video =
      MakeGarbageCollected<HTMLVideoElement>(live_scope.GetDocument());
  bool attached = true;
  EXPECT_EQ(attachment->StartAttachingToMediaElement(video, &attached),
            nullptr);
  EXPECT_FALSE(attached);

  // Dropping the destroyed window and forcing GC must not trip
  // ContextLifecycleObserver's destructor DCHECK.
  destroyed_window = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting();
}

}  // namespace
}  // namespace blink
