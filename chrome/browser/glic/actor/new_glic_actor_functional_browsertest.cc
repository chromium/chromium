// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/new_glic_actor_functional_browsertest.h"

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "net/dns/mock_host_resolver.h"

namespace glic::actor {

using ::optimization_guide::proto::Actions;
using ::optimization_guide::proto::ActionsResult;

namespace {

base::expected<base::Value, std::string> ToExpected(
    content::EvalJsResult result) {
  if (!result.is_ok()) {
    return base::unexpected(result.ExtractError());
  }
  return base::ok(std::move(result).TakeValue());
}

}  // namespace

AsyncActionWaiter::AsyncActionWaiter(content::RenderFrameHost* rfh,
                                     std::string request_id)
    : queue_(rfh), request_id_(std::move(request_id)) {}

base::expected<ActionsResult, std::string> AsyncActionWaiter::Wait() {
  while (true) {
    std::string json_message;
    if (!queue_.WaitForMessage(&json_message)) {
      return base::unexpected("Failed to wait for message from JS.");
    }

    auto json_value = base::JSONReader::ReadAndReturnValueWithError(
        json_message, base::JSON_PARSE_RFC);
    if (!json_value.has_value()) {
      return base::unexpected("Failed to parse JSON result from JS: " +
                              json_value.error().message);
    }

    const base::DictValue* dict = json_value->GetIfDict();
    if (!dict) {
      return base::unexpected("Expected a JSON object from JS.");
    }

    std::optional<std::string_view> id = dict->FindStr("requestId");
    if (!id) {
      return base::unexpected(
          "Expected a string value for `requestId` key in JSON object from "
          "JS");
    }

    if (*id != request_id_) {
      // Message not for us
      continue;
    }

    std::optional<std::string_view> result_base64 = dict->FindStr("result");
    if (!result_base64) {
      return base::unexpected("JSON result missing 'result' field.");
    }

    return ::actor::ParseBase64Proto<ActionsResult>(*result_base64);
  }
}

GlicActorTestClientFunctionalBrowserTestBase::
    GlicActorTestClientFunctionalBrowserTestBase() {
  SetGlicPagePath("/glic/test_client/index.html");
}

GlicActorTestClientFunctionalBrowserTestBase::
    ~GlicActorTestClientFunctionalBrowserTestBase() = default;

void GlicActorTestClientFunctionalBrowserTestBase::SetUpOnMainThread() {
  GlicActorFunctionalBrowserTestMixin<GlicBrowserTest>::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
  ASSERT_OK(WaitForGlicClient(glic_instance()));
  RegisterConversation(glic_instance(), "conversation_id_default");

  // Mock the request handler for NavigationConfirmationRequest to fail-open.
  ASSERT_TRUE(content::ExecJs(FindGlicGuestMainFrame(), R"js(
    (async () => {
      await client.browser
          .selectNavigationConfirmationRequestHandler?.()
          ?.subscribe(
              req => req.onConfirmationDecision(
                  {response: {permissionGranted: true}}));
    })();
  )js"));
}

content::RenderFrameHost*
GlicActorTestClientFunctionalBrowserTestBase::FindGlicGuestMainFrame() {
  GlicInstanceImpl* instance = glic_instance();
  CHECK(instance);
  return instance->host().GetGuestMainFrame();
}

base::expected<base::Value, std::string>
GlicActorTestClientFunctionalBrowserTestBase::EvalJsInGlic(
    std::string_view script) {
  return ToExpected(content::EvalJs(FindGlicGuestMainFrame(), script));
}

base::expected<int, std::string>
GlicActorTestClientFunctionalBrowserTestBase::EvalJsInGlicForInt(
    std::string_view script) {
  ASSIGN_OR_RETURN(base::Value js_result, EvalJsInGlic(script));
  if (std::optional<int> result = js_result.GetIfInt()) {
    return *result;
  }
  return base::unexpected("Expected an integer value from JavaScript.");
}

base::expected<std::string, std::string>
GlicActorTestClientFunctionalBrowserTestBase::EvalJsInGlicForString(
    std::string_view script) {
  ASSIGN_OR_RETURN(base::Value js_result, EvalJsInGlic(script));
  if (std::optional<std::string_view> result = js_result.GetIfStr()) {
    return base::ok(std::string(*result));
  }
  return base::unexpected("Expected a string value from JavaScript.");
}

base::expected<glic::mojom::CancelActionsResult, std::string>
GlicActorTestClientFunctionalBrowserTestBase::CancelActions(TaskId task_id) {
  std::string script = "window.client.browser.cancelActions($1)";
  ASSIGN_OR_RETURN(int result_int, EvalJsInGlicForInt(content::JsReplace(
                                       script, task_id.value())));
  return base::ok(static_cast<glic::mojom::CancelActionsResult>(result_int));
}

base::expected<TaskId, std::string>
GlicActorTestClientFunctionalBrowserTestBase::CreateTask(
    ::actor::webui::mojom::TaskOptionsPtr options) {
  std::string title;
  if (options && options->title) {
    title = content::JsReplace("{title: $1}", *options->title);
  }

  std::string script =
      base::StrCat({"window.client.browser.createTask(", title, ");"});
  ASSIGN_OR_RETURN(int task_id_int, EvalJsInGlicForInt(script));
  return base::ok(TaskId(task_id_int));
}

base::expected<ActionsResult, std::string>
GlicActorTestClientFunctionalBrowserTestBase::PerformActions(
    const Actions& actions) {
  return PerformActionsAsync(actions)->Wait();
}

std::unique_ptr<AsyncActionWaiter>
GlicActorTestClientFunctionalBrowserTestBase::PerformActionsAsync(
    const Actions& actions) {
  // TODO(crbug.com/471254787): Revise PerformActionsAsync to handle async JS
  // calls in a blocking manner in C++.
  std::string serialized_actions;
  CHECK(actions.SerializeToString(&serialized_actions));
  const std::string proto_base64 = base::Base64Encode(serialized_actions);

  static int counter = 0;
  std::string request_id = base::NumberToString(++counter);
  auto waiter =
      std::make_unique<AsyncActionWaiter>(FindGlicGuestMainFrame(), request_id);
  // Script to call PerformActions() and send the result via
  // domAutomationController to be received by the AsyncActionWaiter.
  const std::string script = content::JsReplace(
      R"js(
    (async () => {
      const resultBuffer =
          await window.client.browser.performActions(
              Uint8Array.fromBase64($1).buffer);
      window.domAutomationController.send({
          requestId: $2,
          result: new Uint8Array(resultBuffer).toBase64()
      });
    })();
  )js",
      proto_base64, request_id);

  content::ExecuteScriptAsync(FindGlicGuestMainFrame(), script);

  return waiter;
}

void GlicActorTestClientFunctionalBrowserTestBase::StopActorTask(
    TaskId task_id,
    glic::mojom::ActorTaskStopReason stop_reason) {
  std::string script = R"js(
    (async (taskId, stopReason) => {
      await window.client.browser.stopActorTask(taskId, stopReason);
    })($1, $2)
  )js";
  // Store the result of content::JsReplace in a std::string to make ownership
  // explicit.
  const std::string full_script = content::JsReplace(
      script, task_id.value(), static_cast<int>(stop_reason));
  EXPECT_OK(EvalJsInGlic(full_script));
}

void GlicActorTestClientFunctionalBrowserTestBase::UpdateActorTaskStepProgress(
    TaskId task_id,
    const std::string& step_progress) {
  std::string script =
      "window.client.browser.updateActorTaskStepProgress($1, $2);";
  EXPECT_OK(
      EvalJsInGlic(content::JsReplace(script, task_id.value(), step_progress)));
}

void GlicActorTestClientFunctionalBrowserTestBase::WaitForTaskState(
    TaskId task_id,
    ActorTask::State expected_state) {
  if (actor_keyed_service()->GetTask(task_id)->GetState() == expected_state) {
    return;
  }
  base::RunLoop run_loop;
  base::CallbackListSubscription subscription =
      actor_keyed_service()->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& task) {
            if (task.id() == task_id && task.GetState() == expected_state) {
              run_loop.Quit();
            }
          }));
  run_loop.Run();
}

base::expected<tabs::TabHandle, std::string>
GlicActorTestClientFunctionalBrowserTestBase::CreateActorTab(
    TaskId task_id,
    std::optional<bool> open_in_background,
    std::optional<std::string> initiator_tab_id,
    std::optional<std::string> initiator_window_id) {
  static constexpr std::string_view kCreateActorTabScript = R"js(
    (async (taskId, openInBackground, initiatorTabId, initiatorWindowId) => {
      const options = {};
      if (openInBackground !== null) {
        options.openInBackground = openInBackground;
      }
      if (initiatorTabId !== null) {
        options.initiatorTabId = initiatorTabId;
      }
      if (initiatorWindowId !== null) {
        options.initiatorWindowId = initiatorWindowId;
      }
      const tabData = await window.client.browser.createActorTab(
          taskId, options);
      // "NO_TAB_ID" triggers the parsing error on C++ side.
      return tabData ? tabData.tabId : "NO_TAB_ID";
    })($1, $2, $3, $4)
  )js";
  base::expected<std::string, std::string> result =
      EvalJsInGlicForString(content::JsReplace(
          kCreateActorTabScript, task_id.value(),
          open_in_background ? base::Value(*open_in_background) : base::Value(),
          initiator_tab_id ? base::Value(*initiator_tab_id) : base::Value(),
          initiator_window_id ? base::Value(*initiator_window_id)
                              : base::Value()));
  if (!result.has_value()) {
    return base::unexpected(result.error());
  }
  int tab_id;
  if (!base::StringToInt(result.value(), &tab_id)) {
    return base::unexpected(base::StringPrintf(
        "Failed to parse tab ID %s from TS API.", result.value().c_str()));
  }
  return tabs::TabHandle(tab_id);
}

}  // namespace glic::actor
