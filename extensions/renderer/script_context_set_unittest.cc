// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/renderer/script_context_set.h"

#include <memory>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "base/unguessable_token.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/features/feature.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/renderer/get_script_context.h"
#include "extensions/renderer/scoped_web_frame.h"
#include "extensions/renderer/script_context.h"
#include "extensions/renderer/test_extensions_renderer_client.h"
#include "gin/converter.h"
#include "gin/public/context_holder.h"
#include "gin/public/isolate_holder.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/page/prerender_page_param.mojom.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/platform/scheduler/web_thread_scheduler.h"
#include "third_party/blink/public/platform/web_isolated_world_info.h"
#include "third_party/blink/public/web/web_document_loader.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_local_frame_client.h"
#include "third_party/blink/public/web/web_navigation_control.h"
#include "third_party/blink/public/web/web_navigation_params.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/public/web/web_settings.h"
#include "third_party/blink/public/web/web_view.h"
#include "v8/include/v8.h"

namespace extensions {

TEST(ScriptContextSetTest, Lifecycle) {
  base::test::TaskEnvironment task_environment;
  gin::IsolateHolder isolate_holder(task_environment.GetMainThreadTaskRunner(),
                                    gin::IsolateHolder::IsolateType::kTest);
  ScopedWebFrame web_frame;
  // Used by ScriptContextSet::Register().
  TestExtensionsRendererClient extensions_renderer_client;

  // Do this after construction of the webview, since it may construct the
  // Isolate.
  v8::Isolate* isolate = web_frame.frame()->GetAgentGroupScheduler()->Isolate();
  v8::Isolate::Scope isolate_scope(isolate);

  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> v8_context = v8::Context::New(isolate);
  v8::Context::Scope context_scope(v8_context);
  // ScriptContext relies on gin, it just doesn't look like it from here.
  gin::ContextHolder context_holder(isolate);
  context_holder.SetContext(v8_context);

  ExtensionIdSet active_extensions;
  ScriptContextSet context_set(&active_extensions);
  ScriptContext* context = context_set.Register(
      web_frame.frame(), v8_context, /*world_id=*/0, /*is_webview=*/false);

  // Context is valid and resembles correctness.
  EXPECT_TRUE(context->is_valid());
  EXPECT_EQ(web_frame.frame(), context->web_frame());
  EXPECT_EQ(v8_context, context->v8_context());

  // Context has been correctly added.
  EXPECT_EQ(1u, context_set.size());
  EXPECT_EQ(context, context_set.GetByV8Context(v8_context));

  // Test context is correctly removed.
  context_set.Remove(context);
  EXPECT_EQ(0u, context_set.size());
  EXPECT_EQ(nullptr, context_set.GetByV8Context(v8_context));

  // After removal, the context should be marked for destruction.
  EXPECT_FALSE(context->is_valid());

  // Run loop to do the actual deletion.
  base::RunLoop().RunUntilIdle();
}

TEST(ScriptContextSetTest, GetExistingMainWorldContextForFrame) {
  base::test::TaskEnvironment task_environment;
  gin::IsolateHolder isolate_holder(task_environment.GetMainThreadTaskRunner(),
                                    gin::IsolateHolder::IsolateType::kTest);
  ScopedWebFrame web_frame;
  TestExtensionsRendererClient extensions_renderer_client;

  v8::Isolate* isolate = web_frame.frame()->GetAgentGroupScheduler()->Isolate();
  v8::Isolate::Scope isolate_scope(isolate);
  v8::HandleScope handle_scope(isolate);

  ExtensionIdSet active_extensions;
  ScriptContextSet context_set(&active_extensions);

  // Returns null before any context is registered (and does not force V8
  // context creation).
  EXPECT_EQ(nullptr,
            context_set.GetExistingMainWorldContextForFrame(web_frame.frame()));

  // Isolated-world contexts must not match main-world lookup.
  v8::Local<v8::Context> isolated_v8_context = v8::Context::New(isolate);
  gin::ContextHolder isolated_holder(isolate);
  isolated_holder.SetContext(isolated_v8_context);
  ScriptContext* isolated_context = nullptr;
  {
    v8::Context::Scope context_scope(isolated_v8_context);
    isolated_context =
        context_set.Register(web_frame.frame(), isolated_v8_context,
                             /*world_id=*/1, /*is_webview=*/false);
  }
  EXPECT_FALSE(isolated_context->is_main_world());
  EXPECT_EQ(nullptr,
            context_set.GetExistingMainWorldContextForFrame(web_frame.frame()));

  // Main-world context is discoverable without forcing, and cleared on Remove.
  v8::Local<v8::Context> main_v8_context = v8::Context::New(isolate);
  gin::ContextHolder main_holder(isolate);
  main_holder.SetContext(main_v8_context);
  ScriptContext* main_context = nullptr;
  {
    v8::Context::Scope context_scope(main_v8_context);
    main_context = context_set.Register(web_frame.frame(), main_v8_context,
                                        blink::kMainDOMWorldId,
                                        /*is_webview=*/false);
  }
  EXPECT_TRUE(main_context->is_main_world());
  EXPECT_EQ(main_context,
            context_set.GetExistingMainWorldContextForFrame(web_frame.frame()));

  context_set.Remove(main_context);
  EXPECT_EQ(nullptr,
            context_set.GetExistingMainWorldContextForFrame(web_frame.frame()));

  context_set.Remove(isolated_context);
  base::RunLoop run_loop;
  task_environment.GetMainThreadTaskRunner()->PostTask(FROM_HERE,
                                                       run_loop.QuitClosure());
  run_loop.Run();
}

namespace {

class TestChildFrameClient : public blink::WebLocalFrameClient {
 public:
  void BindToFrame(blink::WebNavigationControl* frame) override {
    navigation_control_ = frame;
  }
  void DidCommitNavigation(blink::WebHistoryCommitType,
                           bool,
                           const network::ParsedPermissionsPolicy&,
                           const blink::DocumentPolicyFeatureState&) override {
    // Pause parsing so CommitNavigation() does not trigger viewport style
    // propagation without a WebFrameWidget.
    if (navigation_control_ && navigation_control_->GetDocumentLoader()) {
      navigation_control_->GetDocumentLoader()->BlockParser();
    }
  }
  void FrameDetached(blink::DetachReason detach_reason) override {
    if (blink::WebNavigationControl* frame =
            navigation_control_.ExtractAsDangling()) {
      frame->Close(detach_reason);
    }
  }
  blink::WebNavigationControl* navigation_control() {
    return navigation_control_;
  }

 private:
  raw_ptr<blink::WebNavigationControl> navigation_control_ = nullptr;
};

class TestParentFrameClient : public blink::WebLocalFrameClient {
 public:
  explicit TestParentFrameClient(TestChildFrameClient* child_client)
      : child_client_(child_client) {}

  void BindToFrame(blink::WebNavigationControl* frame) override {
    frame_ = frame;
  }
  void FrameDetached(blink::DetachReason) override { frame_ = nullptr; }
  blink::WebLocalFrame* CreateChildFrame(
      blink::mojom::TreeScopeType scope,
      const blink::WebString& name,
      const blink::WebString& unique_name,
      bool is_created_by_script,
      const blink::FramePolicy&,
      const blink::WebFrameOwnerProperties&,
      blink::FrameOwnerElementType,
      blink::WebPolicyContainerBindParams,
      ukm::SourceId,
      FinishChildFrameCreationFn finish_creation) override {
    blink::WebLocalFrame* child = frame_->CreateLocalChild(
        scope, child_client_, nullptr, blink::LocalFrameToken());
    finish_creation(child, blink::DocumentToken(), blink::InitiatorStateToken(),
                    mojo::NullRemote(),
                    std::make_unique<base::UnguessableToken>(
                        base::UnguessableToken::Create()),
                    base::UnguessableToken::Create());
    return child;
  }

 private:
  raw_ptr<blink::WebLocalFrame> frame_ = nullptr;
  raw_ptr<TestChildFrameClient> child_client_;
};

}  // namespace

TEST(ScriptContextSetTest, UpdateForReusedWindowPreservesSafeBuiltins) {
  base::test::TaskEnvironment task_environment;
  gin::IsolateHolder isolate_holder(task_environment.GetMainThreadTaskRunner(),
                                    gin::IsolateHolder::IsolateType::kTest);
  TestExtensionsRendererClient extensions_renderer_client;

  TestChildFrameClient child_client;
  TestParentFrameClient parent_client(&child_client);
  std::unique_ptr<blink::scheduler::WebAgentGroupScheduler> scheduler =
      blink::scheduler::WebThreadScheduler::MainThreadScheduler()
          .CreateWebAgentGroupScheduler();
  blink::WebView* view = blink::WebView::Create(
      /*client=*/nullptr, /*is_hidden=*/false, /*prerender_param=*/nullptr,
      /*fenced_frame_mode=*/std::nullopt, /*compositing_enabled=*/false,
      /*widgets_never_composited=*/false, /*opener=*/nullptr,
      mojo::NullAssociatedReceiver(), *scheduler, std::string(), std::nullopt,
      base::UnguessableToken::Create(), nullptr, -1, 0,
      /*is_persistent_widget=*/false);
  base::ScopedClosureRunner close_view(base::BindOnce(
      [](blink::WebView* v) {
        v->Close();
        blink::WebHeap::CollectAllGarbageForTesting();
      },
      view));

  blink::WebLocalFrame* main_frame = blink::WebLocalFrame::CreateMainFrame(
      view, &parent_client, nullptr, mojo::NullRemote(),
      blink::LocalFrameToken(), blink::DocumentToken(),
      base::UnguessableToken::Create(), blink::InitiatorStateToken(), nullptr);
  view->DidAttachLocalMainFrame();
  view->GetSettings()->SetJavaScriptEnabled(true);

  v8::Isolate* isolate = main_frame->GetAgentGroupScheduler()->Isolate();
  v8::Isolate::Scope isolate_scope(isolate);
  v8::HandleScope handle_scope(isolate);

  // Use a local child iframe (non-local-root) so CommitNavigation() works
  // without a WebFrameWidget.
  main_frame->ExecuteScript(
      blink::WebScriptSource("document.documentElement.appendChild("
                             "document.createElement('iframe'));"));
  blink::WebNavigationControl* child_frame = child_client.navigation_control();
  ASSERT_NE(nullptr, child_frame);

  v8::Local<v8::Context> v8_context = v8::Context::New(isolate);
  v8::Context::Scope context_scope(v8_context);
  v8::MicrotasksScope microtasks(v8_context,
                                 v8::MicrotasksScope::kDoNotRunMicrotasks);
  gin::ContextHolder context_holder(isolate);
  context_holder.SetContext(v8_context);

  ExtensionIdSet active_extensions;
  ScriptContextSet context_set(&active_extensions);
  ScriptContext* context =
      context_set.Register(child_frame, v8_context, blink::kMainDOMWorldId,
                           /*is_webview=*/false);
  base::ScopedClosureRunner remove_context(base::BindOnce(
      [](ScriptContextSet* set, ScriptContext* ctx) {
        set->Remove(ctx);
        base::RunLoop run_loop;
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        run_loop.Run();
      },
      &context_set, context));
  ASSERT_EQ(nullptr, context->extension());
  ASSERT_TRUE(context->url().is_empty() || context->url().IsAboutBlank());

  // Simulate author script clobbering a global builtin on initial about:blank.
  v8_context->Global()
      ->Set(v8_context, gin::StringToSymbol(isolate, "JSON"), v8::Null(isolate))
      .Check();

  const GURL iwa_page_url(
      "isolated-app://"
      "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic/page.html");
  child_frame->CommitNavigation(
      blink::WebNavigationParams::CreateWithEmptyHTMLForTesting(iwa_page_url),
      /*extra_data=*/nullptr);

  context_set.UpdateForReusedWindow(context, /*is_webview=*/false);

  EXPECT_EQ(nullptr, context->extension());
  EXPECT_EQ(mojom::ContextType::kWebPage, context->context_type());
  EXPECT_EQ(mojom::ContextType::kWebPage, context->effective_context_type());
  EXPECT_EQ(iwa_page_url, context->url());

  v8::Local<v8::Object> safe_json = context->safe_builtins()->GetJSON();
  ASSERT_FALSE(safe_json.IsEmpty());
  v8::Local<v8::Value> stringify;
  ASSERT_TRUE(
      safe_json->Get(v8_context, gin::StringToSymbol(isolate, "stringify"))
          .ToLocal(&stringify));
  EXPECT_TRUE(stringify->IsFunction());
}

// Ensures that `ScriptContextSet` is isolated to the thread that owns it, so
// lookups from another thread cannot observe the main thread's
// `ScriptContextSet` or touch its `ScriptContext`s or V8 isolate. Regression
// test for crbug.com/587321936.
TEST(ScriptContextSetTest, GetContextByV8ContextIsolatedByThread) {
  base::test::TaskEnvironment task_environment;
  gin::IsolateHolder isolate_holder(task_environment.GetMainThreadTaskRunner(),
                                    gin::IsolateHolder::IsolateType::kTest);
  ScopedWebFrame web_frame;
  TestExtensionsRendererClient extensions_renderer_client;

  v8::Isolate* isolate = web_frame.frame()->GetAgentGroupScheduler()->Isolate();
  v8::Isolate::Scope isolate_scope(isolate);
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> v8_context = v8::Context::New(isolate);
  v8::Context::Scope context_scope(v8_context);
  gin::ContextHolder context_holder(isolate);
  context_holder.SetContext(v8_context);

  ExtensionIdSet active_extensions;
  ScriptContextSet context_set(&active_extensions);
  ScriptContext* context = context_set.Register(
      web_frame.frame(), v8_context, /*world_id=*/0, /*is_webview=*/false);
  base::ScopedClosureRunner remove_context(base::BindOnce(
      [](ScriptContextSet* set, ScriptContext* ctx) {
        set->Remove(ctx);
        // Wait for the `DeleteSoon()` task posted by `Remove()` to run.
        base::RunLoop run_loop;
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        SCOPED_TRACE("Waiting for DeleteSoon() after ScriptContextSet::Remove");
        run_loop.Run();
      },
      &context_set, context));

  EXPECT_EQ(context, ScriptContextSet::GetContextByV8Context(v8_context));
  EXPECT_EQ(context, GetScriptContextFromV8Context(v8_context));

  v8::Local<v8::Context> unregistered_context = v8::Context::New(isolate);
  EXPECT_EQ(nullptr, GetScriptContextFromV8Context(unregistered_context));
  EXPECT_EQ(nullptr, GetScriptContextFromV8Context(v8::Local<v8::Context>()));

  // Because `g_context_set` is `thread_local`, a background non-worker thread
  // must not observe the main thread's `ScriptContextSet` or touch its
  // `ScriptContext`s or V8 isolate.
  base::Thread background_thread("ScriptContextSetBackgroundThread");
  ASSERT_TRUE(background_thread.Start());
  base::RunLoop bg_run_loop;
  background_thread.task_runner()->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<base::SingleThreadTaskRunner> task_runner) {
            gin::IsolateHolder bg_isolate_holder(
                task_runner, gin::IsolateHolder::IsolateType::kTest);
            v8::Isolate* bg_isolate = bg_isolate_holder.isolate();
            v8::Isolate::Scope bg_isolate_scope(bg_isolate);
            v8::HandleScope bg_handle_scope(bg_isolate);
            v8::Local<v8::Context> bg_v8_context = v8::Context::New(bg_isolate);
            v8::Context::Scope bg_context_scope(bg_v8_context);
            EXPECT_EQ(nullptr,
                      ScriptContextSet::GetContextByV8Context(bg_v8_context));
            EXPECT_EQ(nullptr, ScriptContextSet::GetContextByV8Context(
                                   v8::Local<v8::Context>()));
            EXPECT_EQ(nullptr, ScriptContextSet::GetContextByObject(
                                   bg_v8_context->Global()));
            EXPECT_EQ(nullptr, GetScriptContextFromV8Context(bg_v8_context));
          },
          background_thread.task_runner()),
      bg_run_loop.QuitClosure());
  {
    SCOPED_TRACE("Waiting for background thread lookups to complete");
    bg_run_loop.Run();
  }
  background_thread.Stop();
}

}  // namespace extensions
