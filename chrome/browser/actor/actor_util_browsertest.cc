// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_util.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/actor/core/task_source_info.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/dns/mock_host_resolver.h"
#include "pdf/buildflags.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#endif

namespace actor {

namespace {

// A tool request that behaves like a Wait action but allows us to control
// RequiresOpeningWebContents.
class TestToolRequest : public WaitToolRequest {
 public:
  explicit TestToolRequest(bool requires_opening_web_contents)
      : WaitToolRequest(base::Hours(1)),
        requires_opening_web_contents_(requires_opening_web_contents) {}

  bool RequiresOpeningWebContents() const override {
    return requires_opening_web_contents_;
  }

 private:
  const bool requires_opening_web_contents_;
};

}  // namespace

class ActorUtilBrowserTest : public PlatformBrowserTest {
 public:
  ActorUtilBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlic, features::kGlicActor,
                              features::kGlicActorPolicyControlExemption},
        /*disabled_features=*/{features::kGlicWarming});
  }

  void SetUpOnMainThread() override {
#if BUILDFLAG(IS_ANDROID)
    // TODO(crbug.com/517620369): Decouple test from Glic eligibility criteria.
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "Actor requires Android S+ to run";
    }
#endif
    PlatformBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  tabs::TabInterface* active_tab() {
    return chrome_test_utils::GetActiveTab(this);
  }

  content::WebContents* web_contents() { return active_tab()->GetContents(); }

  content::RenderFrameHost* main_frame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  ActorKeyedService* actor_keyed_service() {
    return ActorKeyedService::Get(GetProfile());
  }

  glic::GlicKeyedService* glic_keyed_service() {
    return glic::GlicKeyedService::Get(GetProfile());
  }

  Profile* GetProfile() { return chrome_test_utils::GetProfile(this); }

 private:
  glic::GlicTestEnvironment glic_test_env_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that HasActorTaskPreventingNewWebContents returns true when a task is
// acting and the current action doesn't allow opening new web contents.
IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest, PreventsNewWebContents) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  // Navigate to an initial page first.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL("/title1.html")));

  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  actor::AddTabToTask(*active_tab(), *task);

  auto test_request = std::make_unique<TestToolRequest>(
      /*requires_opening_web_contents=*/false);

  PerformActionsFuture result_future;
  actor_keyed_service()->PerformActions(
      task_id,
      ToRequestList<std::unique_ptr<ToolRequest>>(std::move(test_request)),
      ActorTaskMetadata(), result_future.GetCallback());

  // Wait for the engine to reach kToolInvoke state.
  base::RunLoop run_loop;
  ExecutionEngineStateWaiter waiter(run_loop.QuitClosure(),
                                    task->GetExecutionEngine(),
                                    ExecutionEngine::State::kToolInvoke);
  run_loop.Run();

  // Verify that the task prevents opening new web contents.
  EXPECT_TRUE(actor::HasActorTaskPreventingNewWebContents(main_frame()));

  // Verify that window.open is overridden to load in the same tab.
  const GURL new_url = embedded_test_server()->GetURL("/title2.html");
  content::TestNavigationObserver observer(web_contents());

  // Use ExecJs to ensure a user gesture is provided.
  EXPECT_TRUE(content::ExecJs(
      main_frame(),
      base::StringPrintf("window.open('%s')", new_url.spec().c_str())));
  observer.Wait();

  EXPECT_EQ(web_contents()->GetLastCommittedURL(), new_url);
}

// Tests that HasActorTaskPreventingNewWebContents returns false when a task is
// acting but the current action explicitly allows opening new web contents.
IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest, AllowsNewWebContents) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  actor::AddTabToTask(*active_tab(), *task);

  auto test_request = std::make_unique<TestToolRequest>(
      /*requires_opening_web_contents=*/true);

  PerformActionsFuture result_future;
  actor_keyed_service()->PerformActions(
      task_id,
      ToRequestList<std::unique_ptr<ToolRequest>>(std::move(test_request)),
      ActorTaskMetadata(), result_future.GetCallback());

  // Wait for the engine to reach kToolInvoke state.
  base::RunLoop run_loop;
  ExecutionEngineStateWaiter waiter(run_loop.QuitClosure(),
                                    task->GetExecutionEngine(),
                                    ExecutionEngine::State::kToolInvoke);
  run_loop.Run();

  // Verify that the engine is in kToolInvoke.
  EXPECT_EQ(task->GetExecutionEngine().state(),
            ExecutionEngine::State::kToolInvoke);

  // Verify that the task does NOT prevent opening new web contents.
  EXPECT_FALSE(actor::HasActorTaskPreventingNewWebContents(main_frame()));
}

// Tests that renderer-initiated OpenURLFromTab navigations with a new-tab
// disposition (e.g. modifier-clicked links) are forced into the current tab
// when an actor task disallows opening new WebContents.
IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest,
                       PreventsNewWebContentsViaOpenURLFromTab) {
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL new_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));

  TabListInterface* tab_list =
      TabListInterface::From(active_tab()->GetBrowserWindowInterface());
  ASSERT_TRUE(tab_list);
  ASSERT_EQ(tab_list->GetTabCount(), 1);

  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  actor::AddTabToTask(*active_tab(), *task);

  auto test_request = std::make_unique<TestToolRequest>(
      /*requires_opening_web_contents=*/false);
  PerformActionsFuture result_future;
  actor_keyed_service()->PerformActions(
      task_id,
      ToRequestList<std::unique_ptr<ToolRequest>>(std::move(test_request)),
      ActorTaskMetadata(), result_future.GetCallback());

  base::RunLoop run_loop;
  ExecutionEngineStateWaiter waiter(run_loop.QuitClosure(),
                                    task->GetExecutionEngine(),
                                    ExecutionEngine::State::kToolInvoke);
  run_loop.Run();

  EXPECT_TRUE(actor::HasActorTaskPreventingNewWebContents(main_frame()));

  content::TestNavigationObserver observer(web_contents());
  ASSERT_TRUE(content::ExecJs(
      main_frame(),
      content::JsReplace(
          "const a = document.createElement('a');"
          "a.href = $1;"
          "document.body.appendChild(a);"
          "a.dispatchEvent(new MouseEvent('click', {"
          "  bubbles: true, cancelable: true, ctrlKey: true, metaKey: true"
          "}));",
          new_url)));
  observer.Wait();

  EXPECT_EQ(web_contents()->GetLastCommittedURL(), new_url);
  EXPECT_EQ(tab_list->GetTabCount(), 1);
}

// Tests that renderer-initiated OpenURLFromTab and CreateCustomWebContents
// requests with off-the-record, picture-in-picture, or split-view dispositions
// are suppressed without navigating the current tab or opening a new tab when
// an actor task disallows new WebContents.
IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest,
                       SuppressesSpecialDispositionsForActor) {
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL target_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));

  TabListInterface* tab_list =
      TabListInterface::From(active_tab()->GetBrowserWindowInterface());
  ASSERT_TRUE(tab_list);
  ASSERT_EQ(tab_list->GetTabCount(), 1);

  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  actor::AddTabToTask(*active_tab(), *task);

  auto test_request = std::make_unique<TestToolRequest>(
      /*requires_opening_web_contents=*/false);
  PerformActionsFuture result_future;
  actor_keyed_service()->PerformActions(
      task_id,
      ToRequestList<std::unique_ptr<ToolRequest>>(std::move(test_request)),
      ActorTaskMetadata(), result_future.GetCallback());

  base::RunLoop run_loop;
  ExecutionEngineStateWaiter waiter(run_loop.QuitClosure(),
                                    task->GetExecutionEngine(),
                                    ExecutionEngine::State::kToolInvoke);
  run_loop.Run();

  EXPECT_TRUE(actor::HasActorTaskPreventingNewWebContents(main_frame()));

  class StartedNavigationsObserver : public content::WebContentsObserver {
   public:
    explicit StartedNavigationsObserver(content::WebContents* contents)
        : content::WebContentsObserver(contents) {}

    void DidStartNavigation(
        content::NavigationHandle* navigation_handle) override {
      started_urls_.push_back(navigation_handle->GetURL());
    }

    const std::vector<GURL>& started_urls() const { return started_urls_; }

   private:
    std::vector<GURL> started_urls_;
  };

  StartedNavigationsObserver started_observer(web_contents());
  const ::ui::mojom::WindowOpenDisposition kSuppressedDispositions[] = {
      ::ui::mojom::WindowOpenDisposition::kOffTheRecord,
      ::ui::mojom::WindowOpenDisposition::kNewPictureInPicture,
      ::ui::mojom::WindowOpenDisposition::kNewSplitView,
  };

  for (auto disposition : kSuppressedDispositions) {
    content::OpenURLParams params(target_url, content::Referrer(), disposition,
                                  ::ui::PAGE_TRANSITION_LINK,
                                  /*is_renderer_initiated=*/true);
    params.user_gesture = true;
    params.initiator_frame_token = main_frame()->GetFrameToken();
    params.initiator_process_id =
        main_frame()->GetProcess()->GetID().GetUnsafeValue();
    params.initiator_origin = main_frame()->GetLastCommittedOrigin();
    params.source_site_instance = main_frame()->GetSiteInstance();
    params.source_render_process_id =
        main_frame()->GetProcess()->GetID().GetUnsafeValue();
    params.source_render_frame_id = main_frame()->GetRoutingID();
    EXPECT_EQ(
        web_contents()->OpenURL(params, /*navigation_handle_callback=*/{}),
        nullptr);
  }

  content::WebContentsDelegate* delegate = web_contents()->GetDelegate();
  ASSERT_TRUE(delegate);
  for (auto disposition : kSuppressedDispositions) {
    EXPECT_EQ(delegate->CreateCustomWebContents(
                  main_frame(), main_frame()->GetSiteInstance(),
                  /*is_new_browsing_instance=*/false, initial_url, "",
                  target_url, disposition, blink::mojom::WindowFeatures(),
                  content::StoragePartitionConfig::CreateDefault(GetProfile()),
                  nullptr),
              nullptr);
  }

  EXPECT_EQ(web_contents()->GetLastCommittedURL(), initial_url);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
  EXPECT_EQ(tab_list->GetTabCount(), 1);
  EXPECT_TRUE(started_observer.started_urls().empty());
}

// Tests that renderer-initiated OpenURLFromTab navigations open a new tab when
// the active actor tool explicitly allows opening new WebContents.
IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest,
                       AllowsNewWebContentsViaOpenURLFromTab) {
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL new_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));

  tabs::TabInterface* source_tab = active_tab();
  TabListInterface* tab_list =
      TabListInterface::From(source_tab->GetBrowserWindowInterface());
  ASSERT_TRUE(tab_list);
  ASSERT_EQ(tab_list->GetTabCount(), 1);

  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  actor::AddTabToTask(*source_tab, *task);

  auto test_request = std::make_unique<TestToolRequest>(
      /*requires_opening_web_contents=*/true);
  PerformActionsFuture result_future;
  actor_keyed_service()->PerformActions(
      task_id,
      ToRequestList<std::unique_ptr<ToolRequest>>(std::move(test_request)),
      ActorTaskMetadata(), result_future.GetCallback());

  base::RunLoop run_loop;
  ExecutionEngineStateWaiter waiter(run_loop.QuitClosure(),
                                    task->GetExecutionEngine(),
                                    ExecutionEngine::State::kToolInvoke);
  run_loop.Run();

  EXPECT_FALSE(actor::HasActorTaskPreventingNewWebContents(main_frame()));

  ASSERT_TRUE(content::ExecJs(
      main_frame(),
      content::JsReplace(
          "const a = document.createElement('a');"
          "a.href = $1;"
          "document.body.appendChild(a);"
          "a.dispatchEvent(new MouseEvent('click', {"
          "  bubbles: true, cancelable: true, ctrlKey: true, metaKey: true"
          "}));",
          new_url)));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return tab_list->GetTabCount() == 2; }));
  tabs::TabInterface* new_tab = tab_list->GetTab(0) == source_tab
                                    ? tab_list->GetTab(1)
                                    : tab_list->GetTab(0);
  ASSERT_NE(new_tab, nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(new_tab->GetContents()));

  EXPECT_EQ(source_tab->GetContents()->GetLastCommittedURL(), initial_url);
  EXPECT_EQ(new_tab->GetContents()->GetLastCommittedURL(), new_url);
}

// Tests that HasActorTaskPreventingNewWebContents returns false when no task is
// acting on the tab.
IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest, NoTaskNoPrevention) {
  EXPECT_FALSE(actor::HasActorTaskPreventingNewWebContents(main_frame()));
}

IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest,
                       GetGlicInstanceForTaskNoGlicInstance) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator),
      NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);
  actor::AddTabToTask(*active_tab(), *task);

  EXPECT_EQ(GetGlicInstanceForTask(*task), nullptr);
  EXPECT_FALSE(HasGlicInstanceForTask(*task));
}

IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest,
                       GetGlicInstanceForTaskByGeminiConversationId) {
  glic::GlicInvokeOptions options(
      glic::Target(*active_tab(), glic::ConversationId("conv-123")),
      glic::mojom::InvocationSource::kOsButton);
  options.fre_completion_wait_mode = glic::FreCompletionWaitMode::kNever;
  base::WeakPtr<glic::GlicInstance> instance =
      glic_keyed_service()->Invoke(std::move(options)).instance();
  ASSERT_TRUE(instance);

  TaskId task_id = actor_keyed_service()->CreateTask(
      TaskSourceInfo(
          TaskSourceInfo::Client::kBrowserActuator,
          TaskSourceInfo::Conversation{
              TaskSourceInfo::Conversation::Provider::kGemini, "conv-123"}),
      NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  EXPECT_EQ(GetGlicInstanceForTask(*task), instance.get());
  EXPECT_TRUE(HasGlicInstanceForTask(*task));
}

IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest,
                       GetGlicInstanceForTaskByGlicConversationId) {
  glic::GlicInvokeOptions options(
      glic::Target(*active_tab(), glic::ConversationId("conv-123")),
      glic::mojom::InvocationSource::kOsButton);
  options.fre_completion_wait_mode = glic::FreCompletionWaitMode::kNever;
  base::WeakPtr<glic::GlicInstance> instance =
      glic_keyed_service()->Invoke(std::move(options)).instance();
  ASSERT_TRUE(instance);

  TaskId task_id = actor_keyed_service()->CreateTask(
      TaskSourceInfo(
          TaskSourceInfo::Client::kGlic,
          TaskSourceInfo::Conversation{
              TaskSourceInfo::Conversation::Provider::kGemini, "conv-123"}),
      NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  EXPECT_EQ(GetGlicInstanceForTask(*task), instance.get());
  EXPECT_TRUE(HasGlicInstanceForTask(*task));
}

IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest,
                       GetGlicInstanceForTaskIgnoresUnrelatedTabInstance) {
  glic::GlicInvokeOptions options(
      glic::Target(*active_tab(), glic::ConversationId("conv-456")),
      glic::mojom::InvocationSource::kOsButton);
  options.fre_completion_wait_mode = glic::FreCompletionWaitMode::kNever;
  base::WeakPtr<glic::GlicInstance> instance =
      glic_keyed_service()->Invoke(std::move(options)).instance();
  ASSERT_TRUE(instance);

  TaskId task_id = actor_keyed_service()->CreateTask(
      TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator),
      NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);
  actor::AddTabToTask(*active_tab(), *task);

  EXPECT_EQ(GetGlicInstanceForTask(*task), nullptr);
  EXPECT_FALSE(HasGlicInstanceForTask(*task));
}

IN_PROC_BROWSER_TEST_F(ActorUtilBrowserTest, GetGlicInstanceForTaskByTaskId) {
  glic::GlicInvokeOptions options(
      glic::Target(*active_tab(), glic::NewConversation()),
      glic::mojom::InvocationSource::kOsButton);
  options.fre_completion_wait_mode = glic::FreCompletionWaitMode::kNever;
  base::WeakPtr<glic::GlicInstance> instance =
      glic_keyed_service()->Invoke(std::move(options)).instance();
  ASSERT_TRUE(instance);
  ASSERT_TRUE(instance->GetActorTaskManager());

  mojo::Remote<glic::mojom::ActorHandler> actor_handler;
  mojo::MessagePipe client_pipe;
  instance->GetActorTaskManager()->Bind(
      actor_handler.BindNewPipeAndPassReceiver(),
      mojo::PendingRemote<glic::mojom::ActorClient>(
          std::move(client_pipe.handle0), 0));

  base::test::TestFuture<
      base::expected<int32_t, glic::mojom::CreateTaskErrorReason>>
      create_task_future;
  instance->GetActorTaskManager()->GetClientSessionForTesting()->CreateTask(
      actor::webui::mojom::TaskOptions::New(),
      create_task_future.GetCallback());
  ASSERT_TRUE(create_task_future.Get().has_value());

  ActorTask* task =
      actor_keyed_service()->GetTask(TaskId(create_task_future.Get().value()));
  ASSERT_TRUE(task);
  ASSERT_FALSE(task->source_info().conversation.has_value());

  EXPECT_EQ(GetGlicInstanceForTask(*task), instance.get());
  EXPECT_TRUE(HasGlicInstanceForTask(*task));
}

IN_PROC_BROWSER_TEST_F(
    ActorUtilBrowserTest,
    IsWebContentsBlockedByEnterprisePolicy_DesktopPdfAndSchemePolicies) {
  ActorEnterprisePolicyChecker policy_checker(GetProfile());
  auto set_lists = [&](std::vector<const char*> block_patterns,
                       std::vector<const char*> allow_patterns) {
    base::test::TestFuture<void> on_url_lists_updated;
    base::CallbackListSubscription subscription =
        policy_checker.AddUrlListsUpdateObserver(
            on_url_lists_updated.GetRepeatingCallback());

    base::ListValue blocklist;
    for (const char* p : block_patterns) {
      blocklist.Append(p);
    }
    GetProfile()->GetPrefs()->SetList(
        glic::prefs::kGlicActuationOnWebBlockedForURLs, std::move(blocklist));

    base::ListValue allowlist;
    for (const char* p : allow_patterns) {
      allowlist.Append(p);
    }
    GetProfile()->GetPrefs()->SetList(
        glic::prefs::kGlicActuationOnWebAllowedForURLs, std::move(allowlist));
    ASSERT_TRUE(on_url_lists_updated.Wait());
  };

#if BUILDFLAG(ENABLE_PDF) && !BUILDFLAG(IS_ANDROID)
  ASSERT_NO_FATAL_FAILURE(set_lists({"blocked.example.com"}, {}));

  const GURL blocked_pdf =
      embedded_test_server()->GetURL("blocked.example.com", "/pdf/test.pdf");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_pdf));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  ASSERT_NO_FATAL_FAILURE(set_lists({"*"}, {"allowed.example.com"}));
  const GURL allowed_pdf =
      embedded_test_server()->GetURL("allowed.example.com", "/pdf/test.pdf");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_pdf));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  // Real renderer-created `blob:` PDF URL on an allowlisted origin respects
  // `blob:*` blocklist without being blocked by a bare `*` wildcard.
  const GURL allowed_page_for_pdf_blob =
      embedded_test_server()->GetURL("allowed.example.com", "/title1.html");
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), allowed_page_for_pdf_blob));
  {
    content::TestNavigationObserver navigation_observer(web_contents());
    ASSERT_TRUE(content::ExecJs(
        main_frame(),
        "location.href = URL.createObjectURL("
        "new Blob(['%PDF-1.4\\n'], {type: 'application/pdf'}));"));
    navigation_observer.Wait();
  }
  ASSERT_TRUE(web_contents()->GetLastCommittedURL().SchemeIsBlob());

  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  ASSERT_NO_FATAL_FAILURE(set_lists({"*", "blob:*"}, {"allowed.example.com"}));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));
#endif  // BUILDFLAG(ENABLE_PDF) && !BUILDFLAG(IS_ANDROID)

  // Cross-platform renderer-created `blob:` HTML URL on an allowlisted origin
  // respects `blob:*` without being blocked by a bare `*` wildcard.
  const GURL allowed_page =
      embedded_test_server()->GetURL("allowed.example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_page));
  {
    content::TestNavigationObserver navigation_observer(web_contents());
    ASSERT_TRUE(
        content::ExecJs(main_frame(),
                        "location.href = URL.createObjectURL("
                        "new Blob(['<html></html>'], {type: 'text/html'}));"));
    navigation_observer.Wait();
  }
  ASSERT_TRUE(web_contents()->GetLastCommittedURL().SchemeIsBlob());

  ASSERT_NO_FATAL_FAILURE(set_lists({"*"}, {"allowed.example.com"}));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  ASSERT_NO_FATAL_FAILURE(set_lists({"*", "blob:*"}, {"allowed.example.com"}));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));
}

}  // namespace actor
