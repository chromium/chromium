// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/javascript_dialog_interceptor.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/sensitive_data_taint.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_queue.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace actor {
namespace {

class JavaScriptDialogInterceptorBrowserTestBase : public ActorToolsTest {
 public:
  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    unmanaged_override_ =
        std::make_unique<ScopedUnmanagedForTesting>(GetProfile());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    unmanaged_override_.reset();
    ActorToolsTest::TearDownOnMainThread();
  }

 private:
  std::unique_ptr<ScopedUnmanagedForTesting> unmanaged_override_;
};

std::unique_ptr<ToolRequest> MakeExecuteJsRequest(
    ActorSurfaceHandle surface,
    content::RenderFrameHost* frame,
    const std::string& script_code,
    uint32_t timeout_ms = 5000) {
  auto document_id = optimization_guide::DocumentIdentifierUserData::
                         GetOrCreateForCurrentDocument(frame)
                             ->token();
  return std::make_unique<ExecuteJsToolRequest>(surface, document_id,
                                                script_code, timeout_ms);
}

class JavaScriptDialogInterceptorBrowserTest
    : public JavaScriptDialogInterceptorBrowserTestBase {
 public:
  JavaScriptDialogInterceptorBrowserTest() {
    features_.InitWithFeatures(
        {features::kGlicActor, kActorInterceptJavaScriptDialogs},
        {kGlicSkipBeforeUnloadDialogAndNavigate});
  }

  GURL GetTestPageUrl(std::string_view path = "/title1.html") {
    return embedded_https_test_server().GetURL("example.com", path);
  }

 private:
  base::test::ScopedFeatureList features_;
};

// Non-execute_js actions such as Click do not intercept JavaScript dialogs: an
// async window.alert() triggered by a Click's main-world handler routes to
// TabModalDialogManager and is not attached to the action receipt.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       DoesNotInterceptMainWorldAsyncAlertFromClick) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetTestPageUrl("/actor/page_with_clickable_element.html")));

  ASSERT_TRUE(content::ExecJs(web_contents(), R"JS(
    window.waitlist_done = false;
    document.getElementById('clickable').onclick = () => {
      Promise.resolve().then(() => {
        window.alert('Successfully added to waitlist');
        window.waitlist_done = true;
      });
    };
  )JS"));

  std::optional<int> button_id =
      content::GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeClickRequest(*main_frame(), button_id.value())),
      result.GetCallback());
  dialog_shown_loop.Run();

  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));

  ExpectOkResult(result);
  EXPECT_EQ(true, content::EvalJs(web_contents(), "window.waitlist_done"));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
}

// An async main-world alert triggered and awaited by ExecuteJs is intercepted
// without showing modal UI and recorded on the ExecuteJs action receipt.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       InterceptsMainWorldAsyncAlertFromExecuteJs) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetTestPageUrl("/actor/page_with_clickable_element.html")));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  ASSERT_TRUE(content::ExecJs(web_contents(), R"JS(
    window.waitlist_done = false;
    document.getElementById('clickable').onclick = () => {
      Promise.resolve().then(() => {
        window.alert('Successfully added to waitlist');
        window.waitlist_done = true;
        window.postMessage('waitlist_done', '*');
      });
    };
  )JS"));

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), R"JS(
        new Promise(resolve => {
          window.addEventListener('message', event => {
            if (event.data === 'waitlist_done') {
              resolve('done');
            }
          });
          document.getElementById('clickable').click();
        })
      )JS")),
      result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(true, content::EvalJs(web_contents(), "window.waitlist_done"));
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "Successfully added to waitlist");
}

// Intercepts alerts and confirms fired in a backgrounded actor tab without
// queueing a stale modal dialog when the tab is later re-activated.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       InterceptsDialogsInBackgroundActorTab) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  tabs::TabInterface* actor_tab = active_tab();
  content::WebContents* actor_contents = actor_tab->GetContents();
  const ActorSurfaceHandle actor_surface =
      ActorSurfaceHandle::From(actor_tab->GetHandle());

  // Open a foreground tab so `actor_tab` is backgrounded.
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(GetTestPageUrl("/title2.html")));
  ASSERT_NE(active_tab(), actor_tab);
  ASSERT_FALSE(actor_tab->IsActivated());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(
          actor_surface, actor_contents->GetPrimaryMainFrame(),
          "window.alert('bg alert'); window.confirm('bg confirm');")),
      result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 2u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "bg alert");
  EXPECT_EQ(dialogs[1].type, JavaScriptDialogType::kConfirm);
  EXPECT_EQ(dialogs[1].dialog_message, "bg confirm");

  // Reactivating the background tab should not reveal any queued modal dialog.
  tab_list()->ActivateTab(actor_tab->GetHandle());
  ASSERT_TRUE(
      base::test::RunUntil([actor_tab]() { return actor_tab->IsActivated(); }));
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          actor_contents);
  ASSERT_TRUE(tab_modal_manager);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
}

// Pausing the actor task restores normal TabModalDialogManager behavior for
// user-facing dialogs, and resuming restores interception.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       PausedTaskDoesNotInterceptDialogs) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  // Establish actor control over the tab.
  {
    ActResultFuture init_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
        init_result.GetCallback());
    ExpectOkResult(init_result);
  }

  actor_task().Pause(/*from_actor=*/false);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(), "window.alert('user dialog')");
  dialog_shown_loop.Run();

  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  const std::u16string empty_prompt;
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, &empty_prompt));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  // Resuming enters kReflecting (no interception yet); a subsequent ExecuteJs
  // action intercepts its own dialogs again.
  actor_task().Resume();
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);
  ActResultFuture resumed_result;
  actor_task().Act(ToRequestList(MakeExecuteJsRequest(
                       surface, main_frame(), "window.alert('resumed alert')")),
                   resumed_result.GetCallback());
  ExpectOkResult(resumed_result);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  ASSERT_EQ(resumed_result.Get().size(), 1u);
  const auto& dialogs = resumed_result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "resumed alert");
}

// Intercepts dialogs on headless actor surfaces owned by
// HeadlessWebContentsManager.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       InterceptsDialogsOnHeadlessActorSurface) {
  ScopedHeadlessActorSurface headless =
      actor_keyed_service().CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();
  content::WebContents* contents = handle.Get()->GetWebContents();
  ASSERT_TRUE(content::NavigateToURL(contents, GetTestPageUrl()));

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(handle, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(
          handle, contents->GetPrimaryMainFrame(),
          "window.alert('headless alert'); window.prompt('headless prompt');")),
      result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 2u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "headless alert");
  EXPECT_EQ(dialogs[1].type, JavaScriptDialogType::kPrompt);
  EXPECT_EQ(dialogs[1].dialog_message, "headless prompt");
}

// Verifies intercepted dialogs are populated on ExecuteJsResult when building
// the ActionsResult proto response.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       ProtoResultContainsInterceptedDialogs) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  PerformActionsFuture perform_future;
  const base::TimeTicks start_time = base::TimeTicks::Now();
  actor_keyed_service().PerformActions(
      task_id_,
      ToRequestList(MakeExecuteJsRequest(
          surface, main_frame(),
          "window.alert('Waitlist joined'); window.confirm('Continue?');")),
      ActorTaskMetadata(), perform_future.GetCallback());
  ExpectOkResult(perform_future);

  std::vector<ToolResultWithLatencyInfo> cloned_results = perform_future.Get();

  base::test::TestFuture<
      base::TimeTicks, std::vector<ToolResultWithLatencyInfo>, TaskId, bool,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>,
      std::unique_ptr<optimization_guide::proto::ActionsResult>,
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry>>
      proto_future;
  BuildActionsResultWithObservations(
      *GetProfile(), start_time, std::move(cloned_results), actor_task(),
      /*skip_async_observation_information=*/true, std::nullopt,
      proto_future.GetCallback());

  const std::unique_ptr<optimization_guide::proto::ActionsResult>&
      actions_result = proto_future.Get<5>();
  ASSERT_TRUE(actions_result);
  ASSERT_EQ(actions_result->execute_js_results_size(), 1);
  const auto& execute_js_result = actions_result->execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  ASSERT_EQ(execute_js_result.javascript_dialogs_size(), 2);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).dialog_message(),
            "Waitlist joined");
  EXPECT_EQ(execute_js_result.javascript_dialogs(1).type(),
            ProtoDialog::TYPE_CONFIRM);
  EXPECT_EQ(execute_js_result.javascript_dialogs(1).dialog_message(),
            "Continue?");
  ASSERT_EQ(actions_result->extra_information_size(), 1);
  EXPECT_TRUE(actions_result->extra_information(0).empty());
}

// Verifies intercepted dialogs are still populated on ExecuteJsResult when an
// ExecuteJs action fails without an ExecuteJsResponse (e.g. due to navigation).
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       ProtoResultContainsDialogsOnExecuteJsNavigationFailure) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  PerformActionsFuture perform_future;
  const base::TimeTicks start_time = base::TimeTicks::Now();
  actor_keyed_service().PerformActions(
      task_id_,
      ToRequestList(
          MakeExecuteJsRequest(surface, main_frame(),
                               "window.alert('before nav');"
                               "window.location.href = '/title2.html';"
                               "new Promise(() => {});")),
      ActorTaskMetadata(), perform_future.GetCallback());
  ExpectErrorResult(perform_future,
                    mojom::ActionResultCode::kExecuteJsNavigated);

  ASSERT_EQ(perform_future.Get().size(), 1u);
  EXPECT_FALSE(perform_future.Get()[0]
                   .tool_result.deprecated_action_result()
                   ->execute_js_response);
  EXPECT_EQ(perform_future.Get()[0].tool_name, ExecuteJsToolRequest::kName);

  std::vector<ToolResultWithLatencyInfo> cloned_results = perform_future.Get();
  base::test::TestFuture<
      base::TimeTicks, std::vector<ToolResultWithLatencyInfo>, TaskId, bool,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>,
      std::unique_ptr<optimization_guide::proto::ActionsResult>,
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry>>
      proto_future;
  BuildActionsResultWithObservations(
      *GetProfile(), start_time, std::move(cloned_results), actor_task(),
      /*skip_async_observation_information=*/true, std::nullopt,
      proto_future.GetCallback());

  const std::unique_ptr<optimization_guide::proto::ActionsResult>&
      actions_result = proto_future.Get<5>();
  ASSERT_TRUE(actions_result);
  ASSERT_EQ(actions_result->execute_js_results_size(), 1);
  const auto& execute_js_result = actions_result->execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  ASSERT_EQ(execute_js_result.javascript_dialogs_size(), 1);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).dialog_message(),
            "before nav");
}

// Dialogs fired between actions (while reflecting) are not intercepted and
// show normal modal UI; the next ExecuteJs action dismisses the pre-existing
// dialog without attributing it to its own receipt.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       DoesNotLeakStaleDialogsFromBetweenActions) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  {
    ActResultFuture init_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
        init_result.GetCallback());
    ExpectOkResult(init_result);
  }

  // Trigger a dialog directly on the page while the task is reflecting between
  // turns; it should route to TabModalDialogManager.
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(), "window.alert('between turns');");
  dialog_shown_loop.Run();
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);

  ActResultFuture next_result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "2 + 2")),
      next_result.GetCallback());
  ExpectOkResult(next_result);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  ASSERT_EQ(next_result.Get().size(), 1u);
  ASSERT_TRUE(next_result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response);
  EXPECT_EQ(next_result.Get()[0]
                .tool_result.deprecated_action_result()
                ->execute_js_response->result,
            "4");
  EXPECT_TRUE(next_result.Get()[0].javascript_dialogs.empty());
}

// Defense-in-depth: if TabModalDialogManager is holding an open dialog while an
// ExecuteJs invocation is already in flight (after Invoke()'s initial
// DismissExistingTabModalDialog() call), a subsequent intercepted dialog closes
// it via CloseDialogWithReason(kSubsequentDialogShown) and reports only the
// actor dialog.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       DismissesStaleTabModalDialogOnSubsequentIntercept) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle actor_surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  content::TitleWatcher ready_watcher(web_contents(), u"ready");
  base::RunLoop invoke_loop;
  actor_task().GetExecutionEngine().set_tool_invoke_callback_for_testing(
      invoke_loop.QuitClosure());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(actor_surface, main_frame(), R"JS(
        new Promise(resolve => {
          window.addEventListener('message', event => {
            if (event.data === 'trigger_alert') {
              window.alert('actor alert');
              resolve('done');
            }
          });
          document.title = 'ready';
        })
      )JS",
                                         /*timeout_ms=*/30000)),
      result.GetCallback());
  invoke_loop.Run();
  ASSERT_EQ(u"ready", ready_watcher.WaitAndGetTitle());

  std::optional<javascript_dialogs::TabModalDialogManager::DismissalCause>
      dismissed_cause;
  tab_modal_manager->SetDialogDismissedCallbackForTesting(
      base::BindLambdaForTesting(
          [&](javascript_dialogs::TabModalDialogManager::DismissalCause cause) {
            dismissed_cause = cause;
          }));

  bool stale_closed = false;
  bool stale_accepted = true;
  bool stale_suppressed = true;
  tab_modal_manager->RunJavaScriptDialog(
      web_contents(), main_frame(), content::JAVASCRIPT_DIALOG_TYPE_CONFIRM,
      u"stale modal dialog", u"",
      base::BindLambdaForTesting([&](bool accept, const std::u16string&) {
        stale_closed = true;
        stale_accepted = accept;
      }),
      &stale_suppressed);
  // Ensure the synthetic dialog and callback are cleared before local
  // variables unwind if an early ASSERT fails.
  base::ScopedClosureRunner cleanup_stale_dialog(base::BindOnce(
      [](javascript_dialogs::TabModalDialogManager* manager) {
        manager->SetDialogDismissedCallbackForTesting(base::NullCallback());
        if (manager->IsShowingDialogForTesting()) {
          manager->CloseDialogWithReason(
              javascript_dialogs::TabModalDialogManager::DismissalCause::
                  kCancelDialogsCalled);
        }
      },
      tab_modal_manager));
  ASSERT_FALSE(stale_suppressed);
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  ASSERT_FALSE(stale_closed);

  // Trigger a new alert through the interceptor; RunJavaScriptDialog() should
  // defensively dismiss the stale TabModalDialogManager dialog.
  content::ExecuteScriptAsync(web_contents(),
                              "window.postMessage('trigger_alert', '*');");
  ExpectOkResult(result);

  EXPECT_EQ(dismissed_cause, javascript_dialogs::TabModalDialogManager::
                                 DismissalCause::kSubsequentDialogShown);
  EXPECT_TRUE(stale_closed);
  EXPECT_FALSE(stale_accepted);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "actor alert");
}

// Observing a non-controlled tab via ObserveActorSurfaceOnce() must not
// dismiss a user's open modal JavaScript dialog on that tab.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       ObserveActorSurfaceOnceDoesNotDismissOpenModalDialog) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(
      web_contents(),
      "window.confirm_result = window.confirm('user open confirm');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  actor_task().ObserveActorSurfaceOnce(surface);
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(true, content::EvalJs(web_contents(), "window.confirm_result"));
}

// Entering actor control via AddActorSurface() leaves a pre-existing open modal
// JS dialog showing; invoking ExecuteJs then dismisses it (failing closed for
// confirm / prompt) without recording it, so the renderer unblocks.
IN_PROC_BROWSER_TEST_F(
    JavaScriptDialogInterceptorBrowserTest,
    DismissesPreExistingOpenModalDialogWhenExecuteJsInvokes) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(
      web_contents(),
      "window.confirm_result = window.confirm('pre-existing confirm');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(surface, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
      result.GetCallback());
  ExpectOkResult(result);

  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(false, content::EvalJs(web_contents(), "window.confirm_result"));
  ASSERT_EQ(result.Get().size(), 1u);
  ASSERT_TRUE(result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response);
  EXPECT_EQ(result.Get()[0]
                .tool_result.deprecated_action_result()
                ->execute_js_response->result,
            "2");
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
}

// Resuming a paused task leaves an open foreground modal JS dialog showing
// while reflecting; the subsequent ExecuteJs action dismisses it so the
// renderer does not hang.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       DismissesOpenModalDialogWhenTaskResumes) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  {
    ActResultFuture init_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
        init_result.GetCallback());
    ExpectOkResult(init_result);
  }

  actor_task().Pause(/*from_actor=*/false);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(), "window.alert('paused alert');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  actor_task().Resume();
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  ActResultFuture resumed_result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "2 + 2")),
      resumed_result.GetCallback());
  ExpectOkResult(resumed_result);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  ASSERT_EQ(resumed_result.Get().size(), 1u);
  ASSERT_TRUE(resumed_result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response);
  EXPECT_EQ(resumed_result.Get()[0]
                .tool_result.deprecated_action_result()
                ->execute_js_response->result,
            "4");
  EXPECT_TRUE(resumed_result.Get()[0].javascript_dialogs.empty());
}

// Uninterrupting a task into kReflecting (with no in-flight ExecuteJs) leaves
// an open foreground modal JS dialog showing until a subsequent ExecuteJs
// action is invoked.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       DismissesOpenModalDialogOnUninterruptFromUserControl) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  {
    ActResultFuture init_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
        init_result.GetCallback());
    ExpectOkResult(init_result);
  }

  actor_task().Interrupt(/*retain_user_control=*/true,
                         ActorTask::InterruptReason::kWaitingUserTakeOver);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(),
                              "window.alert('interrupted alert');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  actor_task().Uninterrupt(ActorTask::State::kReflecting);
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "3 + 3")),
      result.GetCallback());
  ExpectOkResult(result);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  ASSERT_EQ(result.Get().size(), 1u);
  ASSERT_TRUE(result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response);
  EXPECT_EQ(result.Get()[0]
                .tool_result.deprecated_action_result()
                ->execute_js_response->result,
            "6");
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
}

// If the user navigates the tab during Interrupt(/*retain_user_control=*/true),
// ActorControlledTabState::PrimaryPageChanged() clears its observed
// WebContents. Uninterrupting into kReflecting re-attaches without dismissing
// the open modal dialog; the subsequent ExecuteJs dismisses it, and Pause()
// still removes the interceptor UserData.
IN_PROC_BROWSER_TEST_F(
    JavaScriptDialogInterceptorBrowserTest,
    DismissesOpenModalDialogOnUninterruptAfterNavigationDuringUserControl) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  {
    ActResultFuture init_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
        init_result.GetCallback());
    ExpectOkResult(init_result);
  }

  actor_task().Interrupt(/*retain_user_control=*/true,
                         ActorTask::InterruptReason::kWaitingUserTakeOver);

  // Navigating while interrupted triggers PrimaryPageChanged() while
  // IsUnderActorControl() is false, detaching ActorControlledTabState from
  // `web_contents()`.
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/title2.html")));

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(
      web_contents(),
      "window.confirm_result = window.confirm('post-nav interrupted "
      "confirm');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  actor_task().Uninterrupt(ActorTask::State::kReflecting);
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(
          surface, main_frame(), "window.alert('after uninterrupt'); 4 + 4")),
      result.GetCallback());
  ExpectOkResult(result);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(false, content::EvalJs(web_contents(), "window.confirm_result"));
  ASSERT_EQ(result.Get().size(), 1u);
  ASSERT_TRUE(result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response);
  EXPECT_EQ(result.Get()[0]
                .tool_result.deprecated_action_result()
                ->execute_js_response->result,
            "8");
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "after uninterrupt");

  // Pausing after post-navigation Uninterrupt() still removes the interceptor
  // attached to the WebContents.
  EXPECT_NE(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
  actor_task().Pause(/*from_actor=*/false);
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
}

// Resuming a paused task leaves a pending background TabModalDialogManager
// alert queued; a subsequent dialog-free ExecuteJs action dismisses it so no
// dialog appears upon reactivation.
IN_PROC_BROWSER_TEST_F(
    JavaScriptDialogInterceptorBrowserTest,
    DismissesPendingTabModalDialogOnResumeWithoutSubsequentAlert) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  tabs::TabInterface* actor_tab = active_tab();
  content::WebContents* actor_contents = actor_tab->GetContents();
  const ActorSurfaceHandle actor_surface =
      ActorSurfaceHandle::From(actor_tab->GetHandle());

  {
    ActResultFuture init_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(
            actor_surface, actor_contents->GetPrimaryMainFrame(), "1 + 1")),
        init_result.GetCallback());
    ExpectOkResult(init_result);
  }

  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(GetTestPageUrl("/title2.html")));
  ASSERT_FALSE(actor_tab->IsActivated());
  actor_task().Pause(/*from_actor=*/false);
  ASSERT_TRUE(content::ExecJs(actor_contents,
                              "window.alert('stale background alert');"));

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          actor_contents);
  ASSERT_TRUE(tab_modal_manager);
  std::optional<javascript_dialogs::TabModalDialogManager::DismissalCause>
      dismissed_cause;
  tab_modal_manager->SetDialogDismissedCallbackForTesting(
      base::BindLambdaForTesting(
          [&](javascript_dialogs::TabModalDialogManager::DismissalCause cause) {
            dismissed_cause = cause;
          }));

  base::ScopedClosureRunner clear_dismissed_callback(base::BindOnce(
      &javascript_dialogs::TabModalDialogManager::
          SetDialogDismissedCallbackForTesting,
      base::Unretained(tab_modal_manager), base::NullCallback()));

  actor_task().Resume();
  EXPECT_EQ(dismissed_cause, std::nullopt);
  EXPECT_TRUE(tab_modal_manager->HasDialogOrPendingDialog());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(
          actor_surface, actor_contents->GetPrimaryMainFrame(), "2 + 2")),
      result.GetCallback());
  ExpectOkResult(result);
  clear_dismissed_callback.RunAndReset();
  EXPECT_EQ(dismissed_cause, javascript_dialogs::TabModalDialogManager::
                                 DismissalCause::kCancelDialogsCalled);
  EXPECT_FALSE(tab_modal_manager->HasDialogOrPendingDialog());
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());

  tab_list()->ActivateTab(actor_tab->GetHandle());
  ASSERT_TRUE(
      base::test::RunUntil([actor_tab]() { return actor_tab->IsActivated(); }));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
}

// Dialogs from a sandboxed opaque-origin iframe (`allow-scripts allow-modals`)
// are still auto-dismissed so they cannot block the renderer, but their text is
// not recorded in `javascript_dialogs` to prevent untrusted prompt injection.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       DoesNotRecordSandboxedIframeDialogs) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  // Create the iframe in the main world because the actor's isolated world
  // enforces Trusted Types by default and blocks raw `iframe.srcdoc`
  // assignments.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"JS(
    window.addEventListener('message', event => {
      if (event.data !== 'spawn_sandbox_iframe') {
        return;
      }
      const iframe = document.createElement('iframe');
      iframe.sandbox = 'allow-scripts allow-modals';
      iframe.srcdoc =
          '<script>' +
          'window.alert("untrusted sandbox alert");' +
          'const c = window.confirm("untrusted sandbox confirm");' +
          'window.parent.postMessage("sandbox_done:" + c, "*");' +
          '<\/script>';
      document.body.appendChild(iframe);
    });
  )JS"));

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), R"JS(
        new Promise(resolve => {
          window.addEventListener('message', event => {
            if (typeof event.data === 'string' &&
                event.data.startsWith('sandbox_done:')) {
              window.alert('main frame alert');
              resolve(event.data);
            }
          });
          window.postMessage('spawn_sandbox_iframe', '*');
        })
      )JS")),
      result.GetCallback());
  ExpectOkResult(result);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  ASSERT_EQ(result.Get().size(), 1u);
  ASSERT_TRUE(result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response);
  EXPECT_EQ(result.Get()[0]
                .tool_result.deprecated_action_result()
                ->execute_js_response->result,
            "\"sandbox_done:false\"");
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "main frame alert");
}

// Dialogs from a non-sandboxed same-origin iframe in the primary page are both
// auto-dismissed and recorded.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       RecordsSameOriginIframeDialogs) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  // Create the iframe in the main world because the actor's isolated world
  // enforces Trusted Types by default and blocks raw `iframe.srcdoc`
  // assignments.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"JS(
    window.addEventListener('message', event => {
      if (event.data !== 'spawn_same_origin_iframe') {
        return;
      }
      const iframe = document.createElement('iframe');
      iframe.srcdoc =
          '<script>' +
          'window.alert("same origin iframe alert");' +
          'window.parent.postMessage("same_origin_done", "*");' +
          '<\/script>';
      document.body.appendChild(iframe);
    });
  )JS"));

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), R"JS(
        new Promise(resolve => {
          window.addEventListener('message', event => {
            if (event.data === 'same_origin_done') {
              resolve('ok');
            }
          });
          window.postMessage('spawn_same_origin_iframe', '*');
        })
      )JS")),
      result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "same origin iframe alert");
}

#if !BUILDFLAG(IS_ANDROID)
// A tab demoted to a headless actor surface retains its former tab's
// TabModalDialogManager UserData; beforeunload dialogs on that demoted surface
// must auto-proceed rather than delegating into the orphaned manager and
// showing an unparented app-modal dialog.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       BeforeUnloadAutoProceedsOnDemotedHeadlessSurface) {
  const GURL beforeunload_url = GetTestPageUrl("/actor/beforeunload.html");
  const GURL target_url = GetTestPageUrl("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), beforeunload_url));
  tabs::TabInterface* actor_tab = active_tab();
  content::WebContents* actor_contents = actor_tab->GetContents();
  const ActorSurfaceHandle actor_surface =
      ActorSurfaceHandle::From(actor_tab->GetHandle());
  content::PrepContentsForBeforeUnloadTest(actor_contents);
  ASSERT_TRUE(actor_contents->NeedToFireBeforeUnloadOrUnloadEvents());
  ASSERT_TRUE(javascript_dialogs::TabModalDialogManager::FromWebContents(
      actor_contents));

  // Open a second tab so demoting `actor_tab` does not close the window.
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(GetTestPageUrl("/title1.html")));
  ASSERT_NE(active_tab(), actor_tab);

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(actor_surface, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());
  actor_task().SetState(ActorTask::State::kReflecting);

  std::optional<ScopedHeadlessActorSurface> headless =
      actor_keyed_service().DemoteTabToHeadlessActorSurface(actor_surface);
  ASSERT_TRUE(headless);
  ASSERT_TRUE(actor_surface.Get());
  ASSERT_FALSE(actor_surface.Get()->IsTab());
  ASSERT_TRUE(javascript_dialogs::TabModalDialogManager::FromWebContents(
      actor_contents));
  ASSERT_EQ(JavaScriptDialogInterceptor::FromWebContents(actor_contents),
            nullptr);

  ASSERT_TRUE(content::NavigateToURL(actor_contents, target_url));
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(actor_contents),
            nullptr);
  EXPECT_EQ(actor_contents->GetLastCommittedURL(), target_url);
  EXPECT_FALSE(actor_contents->NeedToFireBeforeUnloadOrUnloadEvents());
  EXPECT_FALSE(javascript_dialogs::AppModalDialogQueue::GetInstance()
                   ->HasActiveDialog());
}

// Same as above, but when a renderer-initiated navigation fires beforeunload
// during an active ExecuteJs invocation: the request routes through
// JavaScriptDialogInterceptor (creating UserData) and still auto-proceeds
// instead of delegating to the orphaned TabModalDialogManager.
IN_PROC_BROWSER_TEST_F(
    JavaScriptDialogInterceptorBrowserTest,
    BeforeUnloadAutoProceedsOnDemotedHeadlessSurfaceDuringExecuteJs) {
  const GURL beforeunload_url = GetTestPageUrl("/actor/beforeunload.html");
  const GURL target_url = GetTestPageUrl("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), beforeunload_url));
  tabs::TabInterface* actor_tab = active_tab();
  content::WebContents* actor_contents = actor_tab->GetContents();
  const ActorSurfaceHandle actor_surface =
      ActorSurfaceHandle::From(actor_tab->GetHandle());
  content::PrepContentsForBeforeUnloadTest(actor_contents);
  ASSERT_TRUE(actor_contents->NeedToFireBeforeUnloadOrUnloadEvents());
  ASSERT_TRUE(javascript_dialogs::TabModalDialogManager::FromWebContents(
      actor_contents));

  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(GetTestPageUrl("/title1.html")));
  ASSERT_NE(active_tab(), actor_tab);

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(actor_surface, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());

  std::optional<ScopedHeadlessActorSurface> headless =
      actor_keyed_service().DemoteTabToHeadlessActorSurface(actor_surface);
  ASSERT_TRUE(headless);
  ASSERT_TRUE(actor_surface.Get());
  ASSERT_FALSE(actor_surface.Get()->IsTab());
  ASSERT_TRUE(javascript_dialogs::TabModalDialogManager::FromWebContents(
      actor_contents));
  ASSERT_EQ(JavaScriptDialogInterceptor::FromWebContents(actor_contents),
            nullptr);

  content::TestNavigationObserver nav_observer(actor_contents, 1);
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(
          actor_surface, actor_contents->GetPrimaryMainFrame(),
          "window.location.href = '/title2.html'; new Promise(() => {});",
          /*timeout_ms=*/30000)),
      result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kExecuteJsNavigated);
  nav_observer.Wait();

  EXPECT_NE(JavaScriptDialogInterceptor::FromWebContents(actor_contents),
            nullptr);
  EXPECT_EQ(actor_contents->GetLastCommittedURL(), target_url);
  EXPECT_FALSE(actor_contents->NeedToFireBeforeUnloadOrUnloadEvents());
  EXPECT_FALSE(javascript_dialogs::AppModalDialogQueue::GetInstance()
                   ->HasActiveDialog());
}
#endif  // !BUILDFLAG(IS_ANDROID)

// On a regular actor-controlled tab, beforeunload dialogs triggered during an
// ExecuteJs invocation continue delegating through JavaScriptDialogInterceptor
// to TabModalDialogManager / AppModalDialogManager rather than being
// intercepted.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       BeforeUnloadDelegatesToAppModalDialogOnRegularTab) {
  const GURL beforeunload_url = GetTestPageUrl("/actor/beforeunload.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), beforeunload_url));
  content::PrepContentsForBeforeUnloadTest(web_contents());
  ASSERT_TRUE(web_contents()->NeedToFireBeforeUnloadOrUnloadEvents());

  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());
  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(surface, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());
  actor_task().SetState(ActorTask::State::kReflecting);
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(
          surface, main_frame(),
          "window.location.href = '/title2.html'; new Promise(() => {});",
          /*timeout_ms=*/30000)),
      result.GetCallback());
  auto* dialog_queue = javascript_dialogs::AppModalDialogQueue::GetInstance();
  ASSERT_TRUE(base::test::RunUntil(
      [dialog_queue]() { return dialog_queue->HasActiveDialog(); }));
  EXPECT_NE(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
  EXPECT_NE(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);
  javascript_dialogs::AppModalDialogController* dialog =
      dialog_queue->active_dialog();
  ASSERT_TRUE(dialog);
  EXPECT_TRUE(dialog->is_before_unload_dialog());
  dialog->view()->CancelAppModalDialog();

  actor_task().CancelOngoingActions(mojom::ActionResultCode::kActionsCancelled);
  ExpectErrorResult(result, mojom::ActionResultCode::kActionsCancelled);

  // Clear `window.onbeforeunload` so browser teardown is not blocked and wait
  // for the renderer's cancelled beforeunload reply to settle.
  ASSERT_TRUE(content::ExecJs(web_contents(), "window.onbeforeunload = null;"));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), beforeunload_url);
}

// A multi-action Act([ExecuteJs, Click, ExecuteJs]) intercepts dialogs only
// during the ExecuteJs actions, routes the Click's dialog to
// TabModalDialogManager, and copies the ExecuteJs actions with their original
// action indices into ActionsResult.execute_js_results.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       MultiActionActIsolatesDialogsAndIndexesProto) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetTestPageUrl("/actor/page_with_clickable_element.html")));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"JS(
    document.getElementById('clickable').onclick = () => {
      window.alert('from click');
    };
  )JS"));
  std::optional<int> button_id =
      content::GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());

  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());
  PerformActionsFuture perform_future;
  const base::TimeTicks start_time = base::TimeTicks::Now();
  actor_keyed_service().PerformActions(
      task_id_,
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(),
                                         "window.alert('first js'); 1"),
                    MakeClickRequest(*main_frame(), *button_id),
                    MakeExecuteJsRequest(surface, main_frame(),
                                         "window.alert('second js'); 2")),
      ActorTaskMetadata(), perform_future.GetCallback());

  dialog_shown_loop.Run();
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));

  ExpectOkResult(perform_future);

  const auto& results = perform_future.Get();
  ASSERT_EQ(results.size(), 3u);
  ASSERT_EQ(results[0].javascript_dialogs.size(), 1u);
  EXPECT_EQ(results[0].javascript_dialogs[0].dialog_message, "first js");
  EXPECT_TRUE(results[1].javascript_dialogs.empty());
  ASSERT_EQ(results[2].javascript_dialogs.size(), 1u);
  EXPECT_EQ(results[2].javascript_dialogs[0].dialog_message, "second js");

  std::vector<ToolResultWithLatencyInfo> cloned_results = results;
  base::test::TestFuture<
      base::TimeTicks, std::vector<ToolResultWithLatencyInfo>, TaskId, bool,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>,
      std::unique_ptr<optimization_guide::proto::ActionsResult>,
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry>>
      proto_future;
  BuildActionsResultWithObservations(
      *GetProfile(), start_time, std::move(cloned_results), actor_task(),
      /*skip_async_observation_information=*/true, std::nullopt,
      proto_future.GetCallback());

  const std::unique_ptr<optimization_guide::proto::ActionsResult>&
      actions_result = proto_future.Get<5>();
  ASSERT_TRUE(actions_result);
  ASSERT_EQ(actions_result->execute_js_results_size(), 2);

  const auto& first_proto = actions_result->execute_js_results(0);
  EXPECT_EQ(first_proto.index_of_execute_js_action(), 0);
  EXPECT_EQ(first_proto.result(), "1");
  ASSERT_EQ(first_proto.javascript_dialogs_size(), 1);
  EXPECT_EQ(first_proto.javascript_dialogs(0).type(), ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(first_proto.javascript_dialogs(0).dialog_message(), "first js");

  const auto& second_proto = actions_result->execute_js_results(1);
  EXPECT_EQ(second_proto.index_of_execute_js_action(), 2);
  EXPECT_EQ(second_proto.result(), "2");
  ASSERT_EQ(second_proto.javascript_dialogs_size(), 1);
  EXPECT_EQ(second_proto.javascript_dialogs(0).type(), ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(second_proto.javascript_dialogs(0).dialog_message(), "second js");
}

// Non-ExecuteJs actions (such as Wait) do not dismiss a pre-existing modal
// dialog on an actor-controlled tab.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       NonExecuteJsActionDoesNotDismissPreExistingModalDialog) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(),
                              "window.alert('pre-existing alert');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(surface, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());

  std::unique_ptr<ToolRequest> wait_request =
      std::make_unique<WaitToolRequest>(base::Milliseconds(10), surface);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(wait_request)),
                   result.GetCallback());
  ExpectOkResult(result);
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());

  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
}

// ExecuteJs requests rejected during TOCTOU/taint checks must not dismiss a
// pre-existing modal dialog.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       RejectedExecuteJsDoesNotDismissPreExistingModalDialog) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(), "window.alert('keep me open');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  // Stale document identifier fails TOCTOU with kFrameWentAway.
  {
    std::unique_ptr<ToolRequest> stale_request =
        std::make_unique<ExecuteJsToolRequest>(
            surface, base::UnguessableToken::Create(), "1 + 1");
    ActResultFuture stale_result;
    actor_task().Act(ToRequestList(std::move(stale_request)),
                     stale_result.GetCallback());
    ExpectErrorResult(stale_result, mojom::ActionResultCode::kFrameWentAway);
    EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  }

  // Tainted document fails TOCTOU with kExecuteJsDocumentTainted.
  TaintDocument(*main_frame());
  {
    ActResultFuture tainted_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
        tainted_result.GetCallback());
    ExpectErrorResult(tainted_result,
                      mojom::ActionResultCode::kExecuteJsDocumentTainted);
    EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  }

  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
}

// A background-tab Click leaves an alert pending in TabModalDialogManager; a
// subsequent ExecuteJs dismisses it without recording it in its own receipt.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       ExecuteJsDismissesDialogLeftByEarlierClick) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetTestPageUrl("/actor/page_with_clickable_element.html")));
  tabs::TabInterface* actor_tab = active_tab();
  content::WebContents* actor_contents = actor_tab->GetContents();
  const ActorSurfaceHandle actor_surface =
      ActorSurfaceHandle::From(actor_tab->GetHandle());

  ASSERT_TRUE(content::ExecJs(actor_contents, R"JS(
    document.getElementById('clickable').onclick = () => {
      window.alert('bg click alert');
    };
  )JS"));
  std::optional<int> button_id = content::GetDOMNodeId(
      *actor_contents->GetPrimaryMainFrame(), "button#clickable");
  ASSERT_TRUE(button_id);

  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(GetTestPageUrl("/title2.html")));
  ASSERT_FALSE(actor_tab->IsActivated());

  ActResultFuture click_result;
  actor_task().Act(ToRequestList(MakeClickRequest(
                       *actor_contents->GetPrimaryMainFrame(), *button_id)),
                   click_result.GetCallback());
  ExpectOkResult(click_result);
  ASSERT_EQ(click_result.Get().size(), 1u);
  EXPECT_TRUE(click_result.Get()[0].javascript_dialogs.empty());

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          actor_contents);
  ASSERT_TRUE(tab_modal_manager);
  ASSERT_TRUE(tab_modal_manager->HasDialogOrPendingDialog());

  std::optional<javascript_dialogs::TabModalDialogManager::DismissalCause>
      dismissed_cause;
  tab_modal_manager->SetDialogDismissedCallbackForTesting(
      base::BindLambdaForTesting(
          [&](javascript_dialogs::TabModalDialogManager::DismissalCause cause) {
            dismissed_cause = cause;
          }));
  base::ScopedClosureRunner clear_dismissed_callback(base::BindOnce(
      &javascript_dialogs::TabModalDialogManager::
          SetDialogDismissedCallbackForTesting,
      base::Unretained(tab_modal_manager), base::NullCallback()));

  ActResultFuture js_result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(
          actor_surface, actor_contents->GetPrimaryMainFrame(), "2 + 2")),
      js_result.GetCallback());
  ExpectOkResult(js_result);
  clear_dismissed_callback.RunAndReset();

  EXPECT_EQ(dismissed_cause, javascript_dialogs::TabModalDialogManager::
                                 DismissalCause::kCancelDialogsCalled);
  EXPECT_FALSE(tab_modal_manager->HasDialogOrPendingDialog());
  ASSERT_EQ(js_result.Get().size(), 1u);
  ASSERT_TRUE(js_result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response);
  EXPECT_EQ(js_result.Get()[0]
                .tool_result.deprecated_action_result()
                ->execute_js_response->result,
            "4");
  EXPECT_TRUE(js_result.Get()[0].javascript_dialogs.empty());
}

// While ExecuteJs runs on controlled tab A, a sibling controlled tab B (on a
// distinct origin so its modal dialog cannot block tab A's renderer) continues
// showing normal modal dialogs and is not intercepted.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       MultiTabOnlyInterceptsExecuteJsTargetTab) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  tabs::TabInterface* tab_a = active_tab();
  content::WebContents* contents_a = tab_a->GetContents();
  const ActorSurfaceHandle surface_a =
      ActorSurfaceHandle::From(tab_a->GetHandle());

  const GURL tab_b_url =
      embedded_https_test_server().GetURL("foo.com", "/title2.html");
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(tab_b_url));
  tabs::TabInterface* tab_b = active_tab();
  ASSERT_NE(tab_b, tab_a);
  content::WebContents* contents_b = tab_b->GetContents();
  const ActorSurfaceHandle surface_b =
      ActorSurfaceHandle::From(tab_b->GetHandle());

  for (ActorSurfaceHandle surface : {surface_a, surface_b}) {
    base::test::TestFuture<mojom::ActionResultPtr> add_result;
    actor_task().AddActorSurface(surface, /*stop_task_on_detach=*/false,
                                 add_result.GetCallback());
    ExpectOkResult(*add_result.Get());
  }

  content::TitleWatcher ready_watcher(contents_a, u"ready");
  base::RunLoop invoke_loop;
  actor_task().GetExecutionEngine().set_tool_invoke_callback_for_testing(
      invoke_loop.QuitClosure());

  ActResultFuture result_a;
  actor_task().Act(ToRequestList(MakeExecuteJsRequest(
                       surface_a, contents_a->GetPrimaryMainFrame(),
                       R"JS(
        new Promise(resolve => {
          window.addEventListener('message', event => {
            if (event.data === 'finish_a') {
              window.alert('tab a alert');
              resolve('done');
            }
          });
          document.title = 'ready';
        })
      )JS",
                       /*timeout_ms=*/30000)),
                   result_a.GetCallback());
  invoke_loop.Run();
  ASSERT_EQ(u"ready", ready_watcher.WaitAndGetTitle());

  auto* tab_b_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(contents_b);
  ASSERT_TRUE(tab_b_manager);
  base::RunLoop tab_b_dialog_loop;
  tab_b_manager->SetDialogShownCallbackForTesting(
      tab_b_dialog_loop.QuitClosure());
  content::ExecuteScriptAsync(contents_b, "window.alert('tab b alert');");
  tab_b_dialog_loop.Run();

  EXPECT_TRUE(tab_b_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(contents_b),
            nullptr);
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(contents_b), nullptr);

  // Tab A's alert is still intercepted while tab B's modal dialog is showing.
  content::ExecuteScriptAsync(contents_a,
                              "window.postMessage('finish_a', '*');");
  ExpectOkResult(result_a);

  ASSERT_EQ(result_a.Get().size(), 1u);
  const auto& dialogs = result_a.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].type, JavaScriptDialogType::kAlert);
  EXPECT_EQ(dialogs[0].dialog_message, "tab a alert");

  EXPECT_TRUE(tab_b_manager->HandleJavaScriptDialog(
      contents_b, /*accept=*/true, /*prompt_override=*/nullptr));
}

// An unawaited setTimeout alert scheduled by ExecuteJs that fires after
// ExecuteJs returns is not intercepted and shows normal modal UI.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       LateDialogAfterExecuteJsReturnsIsNotIntercepted) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), R"JS(
        window.addEventListener('message', event => {
          if (event.data === 'fire_late') {
            setTimeout(() => window.alert('late alert'), 0);
          }
        }, {once: true});
        'returned';
      )JS")),
      result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(),
                              "window.postMessage('fire_late', '*');");
  dialog_shown_loop.Run();

  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
}

// Cancelling an in-flight ExecuteJs closes the interception window and clears
// any buffered dialogs so subsequent alerts show modal UI.
IN_PROC_BROWSER_TEST_F(
    JavaScriptDialogInterceptorBrowserTest,
    CancelledExecuteJsDeactivatesInterceptionAndClearsBuffer) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  content::TitleWatcher alerted_watcher(web_contents(), u"alerted");
  base::RunLoop invoke_loop;
  actor_task().GetExecutionEngine().set_tool_invoke_callback_for_testing(
      invoke_loop.QuitClosure());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), R"JS(
        window.alert('before cancel');
        document.title = 'alerted';
        new Promise(() => {});
      )JS",
                                         /*timeout_ms=*/30000)),
      result.GetCallback());
  invoke_loop.Run();
  ASSERT_EQ(u"alerted", alerted_watcher.WaitAndGetTitle());
  ASSERT_NE(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
  ASSERT_NE(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);

  actor_task().CancelOngoingActions(mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);
  EXPECT_TRUE(
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
          .empty());
  ExpectErrorResult(result, mojom::ActionResultCode::kActionsCancelled);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(), "window.alert('after cancel');");
  dialog_shown_loop.Run();
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
}

// Interrupting with user control mid-ExecuteJs suspends interception so the
// user sees normal dialogs; uninterrupting back to actor control while
// ExecuteJs is still invoking dismisses the dialog without recording it and
// restores interception.
IN_PROC_BROWSER_TEST_F(
    JavaScriptDialogInterceptorBrowserTest,
    UninterruptMidExecuteJsDismissesDialogOpenedDuringUserControl) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  content::TitleWatcher ready_watcher(web_contents(), u"ready");
  base::RunLoop invoke_loop;
  actor_task().GetExecutionEngine().set_tool_invoke_callback_for_testing(
      invoke_loop.QuitClosure());

  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeExecuteJsRequest(surface, main_frame(), R"JS(
        new Promise(resolve => {
          window.addEventListener('message', event => {
            if (event.data === 'done') {
              resolve('ok');
            }
          });
          document.title = 'ready';
        })
      )JS",
                                         /*timeout_ms=*/30000)),
      result.GetCallback());
  invoke_loop.Run();
  ASSERT_EQ(u"ready", ready_watcher.WaitAndGetTitle());

  actor_task().Interrupt(/*retain_user_control=*/true,
                         ActorTask::InterruptReason::kWaitingUserTakeOver);
  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  base::RunLoop dialog_shown_loop;
  tab_modal_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(web_contents(),
                              "window.alert('during user control');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  actor_task().Uninterrupt(ActorTask::State::kActing);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_NE(JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
            nullptr);

  content::ExecuteScriptAsync(web_contents(),
                              "window.postMessage('done', '*');");
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
}

// Outside ExecuteJs on a headless actor surface, dialogs are suppressed by
// WebContentsImpl without hanging, creating interceptor UserData, or recording.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorBrowserTest,
                       HeadlessNonExecuteJsDialogSuppressedWithoutRecording) {
  ScopedHeadlessActorSurface headless =
      actor_keyed_service().CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();
  content::WebContents* contents = handle.Get()->GetWebContents();
  ASSERT_TRUE(content::NavigateToURL(contents, GetTestPageUrl()));

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(handle, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());
  actor_task().SetState(ActorTask::State::kReflecting);

  EXPECT_EQ(JavaScriptDialogInterceptor::MaybeGetForWebContents(contents),
            nullptr);
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(contents), nullptr);
  EXPECT_EQ(false, content::EvalJs(contents,
                                   "window.alert('h'); window.confirm('c');"));
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(contents), nullptr);
  EXPECT_TRUE(
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*contents).empty());
}

class JavaScriptDialogInterceptorDisabledBrowserTest
    : public JavaScriptDialogInterceptorBrowserTestBase {
 public:
  JavaScriptDialogInterceptorDisabledBrowserTest() {
    // Enable `kActorExecuteJsTool` while disabling
    // `kActorInterceptJavaScriptDialogs` to verify dialog interception is
    // controlled independently of ExecuteJs.
    features_.InitWithFeatures({features::kGlicActor, kActorExecuteJsTool},
                               {kActorInterceptJavaScriptDialogs});
  }

 private:
  base::test::ScopedFeatureList features_;
};

// When kActorInterceptJavaScriptDialogs is disabled (even if
// kActorExecuteJsTool is enabled), pre-existing modal dialogs remain open
// across AddActorSurface(), Resume(), and ExecuteJs invocation, and dialogs
// fired during ExecuteJs continue delegating to TabModalDialogManager without
// creating interceptor UserData.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorDisabledBrowserTest,
                       DisablesInterception) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/title1.html")));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  auto open_modal_alert = [&](std::string_view script) {
    base::RunLoop dialog_shown_loop;
    tab_modal_manager->SetDialogShownCallbackForTesting(
        dialog_shown_loop.QuitClosure());
    content::ExecuteScriptAsync(web_contents(), script);
    dialog_shown_loop.Run();
  };

  // A pre-existing modal dialog opened before actor control begins must remain
  // open across AddActorSurface().
  open_modal_alert("window.alert('pre-existing alert');");
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(surface, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());
  actor_task().SetState(ActorTask::State::kReflecting);

  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  // New dialogs fired while under actor control still delegate to
  // TabModalDialogManager.
  open_modal_alert("window.alert('killswitch alert');");
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  // A modal dialog opened while paused must also remain open across Resume().
  actor_task().Pause(/*from_actor=*/false);
  open_modal_alert("window.alert('paused alert');");
  ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

  actor_task().Resume();
  EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
  EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);
  EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
      web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  // Dialogs fired by ExecuteJs itself also delegate to TabModalDialogManager
  // without attaching interceptor UserData or recording dialogs.
  {
    base::RunLoop dialog_shown_loop;
    tab_modal_manager->SetDialogShownCallbackForTesting(
        dialog_shown_loop.QuitClosure());
    ActResultFuture result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(
            surface, main_frame(), "window.alert('execute_js alert'); 1 + 1",
            /*timeout_ms=*/30000)),
        result.GetCallback());
    dialog_shown_loop.Run();
    EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
    EXPECT_EQ(
        JavaScriptDialogInterceptor::MaybeGetForWebContents(web_contents()),
        nullptr);
    EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
              nullptr);
    EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
        web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
    ExpectOkResult(result);
    ASSERT_EQ(result.Get().size(), 1u);
    ASSERT_TRUE(result.Get()[0]
                    .tool_result.deprecated_action_result()
                    ->execute_js_response);
    EXPECT_EQ(result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response->result,
              "2");
    EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
  }

  // A pre-existing modal alert remains open when ExecuteJs invokes with the
  // feature disabled, and ExecuteJs completes once it is manually dismissed.
  {
    open_modal_alert("window.alert('pre-existing before execute_js');");
    ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());

    base::RunLoop invoke_loop;
    actor_task().GetExecutionEngine().set_tool_invoke_callback_for_testing(
        invoke_loop.QuitClosure());
    ActResultFuture result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "2 + 2",
                                           /*timeout_ms=*/30000)),
        result.GetCallback());
    invoke_loop.Run();
    EXPECT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
    EXPECT_EQ(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
              nullptr);
    EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
        web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
    ExpectOkResult(result);
    ASSERT_EQ(result.Get().size(), 1u);
    ASSERT_TRUE(result.Get()[0]
                    .tool_result.deprecated_action_result()
                    ->execute_js_response);
    EXPECT_EQ(result.Get()[0]
                  .tool_result.deprecated_action_result()
                  ->execute_js_response->result,
              "4");
    EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
  }
}

class JavaScriptDialogInterceptorFieldTrialBrowserTest
    : public JavaScriptDialogInterceptorBrowserTestBase {
 public:
  JavaScriptDialogInterceptorFieldTrialBrowserTest() {
    features_.InitWithFeaturesAndParameters(
        {{features::kGlicActor, {}}, {kActorInterceptJavaScriptDialogs, {}}},
        {});
  }

 private:
  base::test::ScopedFeatureList features_;
};

// Non-actor dialogs, reflecting-state dialogs, non-ExecuteJs action dialogs,
// and dialog-free ExecuteJs invocations must not prematurely activate the
// `kActorInterceptJavaScriptDialogs` Finch field trial.
IN_PROC_BROWSER_TEST_F(JavaScriptDialogInterceptorFieldTrialBrowserTest,
                       DoesNotActivateFieldTrialUntilActorDialog) {
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(kActorInterceptJavaScriptDialogs);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL(
          "example.com", "/actor/page_with_clickable_element.html")));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"JS(
    document.getElementById('clickable').onclick = () => {
      window.alert('click alert');
    };
  )JS"));
  std::optional<int> button_id =
      content::GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  auto run_and_dismiss_alert = [&](std::string_view script) {
    base::RunLoop dialog_shown_loop;
    tab_modal_manager->SetDialogShownCallbackForTesting(
        dialog_shown_loop.QuitClosure());
    content::ExecuteScriptAsync(web_contents(), script);
    dialog_shown_loop.Run();
    ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
    EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
        web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
    EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  };

  // (a) Regular non-actor JS dialog must not activate the trial.
  ASSERT_NO_FATAL_FAILURE(
      run_and_dismiss_alert("window.alert('non-actor alert');"));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // (b) Entering actor control and firing a dialog in kReflecting must not
  // activate the trial.
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());
  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  actor_task().AddActorSurface(surface, /*stop_task_on_detach=*/false,
                               add_result.GetCallback());
  ExpectOkResult(*add_result.Get());
  actor_task().SetState(ActorTask::State::kReflecting);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  ASSERT_NO_FATAL_FAILURE(
      run_and_dismiss_alert("window.alert('reflecting alert');"));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // (c) A Click firing a JS dialog must not activate the trial.
  {
    base::RunLoop dialog_shown_loop;
    tab_modal_manager->SetDialogShownCallbackForTesting(
        dialog_shown_loop.QuitClosure());
    ActResultFuture click_result;
    actor_task().Act(ToRequestList(MakeClickRequest(*main_frame(), *button_id)),
                     click_result.GetCallback());
    dialog_shown_loop.Run();
    ASSERT_TRUE(tab_modal_manager->IsShowingDialogForTesting());
    EXPECT_TRUE(tab_modal_manager->HandleJavaScriptDialog(
        web_contents(), /*accept=*/true, /*prompt_override=*/nullptr));
    ExpectOkResult(click_result);
  }
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // (d) A dialog-free ExecuteJs invocation must not activate the trial.
  {
    ActResultFuture js_result;
    actor_task().Act(
        ToRequestList(MakeExecuteJsRequest(surface, main_frame(), "1 + 1")),
        js_result.GetCallback());
    ExpectOkResult(js_result);
  }
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // (e) Firing a JS dialog during ExecuteJs queries the feature flag, activates
  // the trial, and intercepts the dialog without modal UI.
  ActResultFuture alert_result;
  actor_task().Act(ToRequestList(MakeExecuteJsRequest(
                       surface, main_frame(), "window.alert('actor alert');")),
                   alert_result.GetCallback());
  ExpectOkResult(alert_result);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());
  ASSERT_EQ(alert_result.Get().size(), 1u);
  ASSERT_EQ(alert_result.Get()[0].javascript_dialogs.size(), 1u);
  EXPECT_EQ(alert_result.Get()[0].javascript_dialogs[0].dialog_message,
            "actor alert");
}

}  // namespace
}  // namespace actor
