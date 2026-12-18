// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/glic_actor_interactive_uitest_common.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"
#include "base/functional/callback.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/to_string.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/glic/host/context/glic_page_context_fetcher.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_interactive_test.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/interaction/webcontents_interaction_test_util.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/events/platform/platform_event_source.h"

namespace glic::test {

namespace apc = ::optimization_guide::proto;

using ::actor::TaskId;
using apc::Actions;
using apc::ActionsResult;
using apc::AnnotatedPageContent;
using apc::ClickAction;
using ClickType = apc::ClickAction::ClickType;
using ClickCount = apc::ClickAction::ClickCount;
using apc::ContentNode;
using ::content::EvalJs;
using ::content::EvalJsResult;
using ::content::JsReplace;
using ::content::RenderFrameHost;
using ::content::WebContents;
using ::tabs::TabHandle;
using ::tabs::TabInterface;
using MultiStep = GlicActorUiTest::MultiStep;

// static
std::string GlicActorUiTest::EncodeActionProto(const Actions& action) {
  return base::Base64Encode(action.SerializeAsString());
}

// static
std::optional<ActionsResult> GlicActorUiTest::DecodeActionsResultProto(
    const std::string& base64_proto) {
  std::string decoded_proto;
  if (!base::Base64Decode(base64_proto, &decoded_proto)) {
    return std::nullopt;
  }
  optimization_guide::proto::ActionsResult actions_result;
  if (!actions_result.ParseFromString(decoded_proto)) {
    return std::nullopt;
  }
  return actions_result;
}

GlicActorUiTest::GlicActorUiTest() {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {// Increase timeout since tests are timing out with ASAN builds.
       {features::kGlicWebClientLoadTimes,
        {{features::kGlicMaxLoadingTimeMs.name, "30000"}}},
       {features::kGlicActor, {}},
       {features::kGlicActorPolicyControlExemption, {}},
       // Decrease the timeout for observation delays to prevent test timeouts
       // on slow builders.
       {actor::kActorObservationDelay,
        {{actor::kActorObservationDelayTimeout.name, "3s"}}},
       {features::kGlicActorToctouValidation, {}},
       {optimization_guide::features::
            kAnnotatedPageContentWithActionableElements,
        {}}},
      /*disabled_features=*/{});
  SetGlicPagePath("/glic/test_client/index.html");
}
GlicActorUiTest::~GlicActorUiTest() = default;

void GlicActorUiTest::SetUp() {
  // Prevent native and Aura-synthesized OS mouse events from interfering with
  // page mouse event logs (e.g., if the idle OS cursor rests over a target
  // element). Actor tools inject input directly into Blink.
  old_ignore_native_platform_events_ =
      ui::PlatformEventSource::ShouldIgnoreNativePlatformEvents();
  ui::PlatformEventSource::SetIgnoreNativePlatformEvents(true);
  GlicBrowserInteractiveTest::SetUp();
}

void GlicActorUiTest::TearDown() {
  GlicBrowserInteractiveTest::TearDown();
  ui::PlatformEventSource::SetIgnoreNativePlatformEvents(
      old_ignore_native_platform_events_);
}

void GlicActorUiTest::SetUpOnMainThread() {
  embedded_test_server()->ServeFilesFromSourceDirectory("components/test/data");
  embedded_https_test_server().ServeFilesFromSourceDirectory(
      "components/test/data");
  // Add rule for resolving cross origin host names.
  GlicBrowserInteractiveTest::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
  if (!embedded_https_test_server().Started()) {
    ASSERT_TRUE(embedded_https_test_server().Start());
  }
}

const actor::ActorTask* GlicActorUiTest::GetActorTask() {
  auto* actor_service = actor::ActorKeyedService::Get(browser()->GetProfile());
  return actor_service->GetTask(task_id_);
}

GlicInstanceImpl* GlicActorUiTest::GetActorGlicInstance() {
  if (!glic_instance_id_) {
    auto* instance = GetOnlyGlicInstance();
    CHECK(instance);
    glic_instance_id_ = instance->id();
  }
  auto* instance = GetInstanceById(*glic_instance_id_);
  CHECK(instance);
  return instance;
}

content::WebContents* GlicActorUiTest::GetGlicContents() {
  content::RenderFrameHost* guest_frame =
      GetActorGlicInstance()->host().GetGuestMainFrame();
  CHECK(guest_frame);
  return content::WebContents::FromRenderFrameHost(guest_frame);
}

MultiStep GlicActorUiTest::ExecuteAction(ActionProtoProvider proto_provider,
                                         ExpectedErrorResult expected_result) {
  auto result_buffer = std::make_unique<std::optional<EvalJsResult>>();
  std::optional<EvalJsResult>* buffer_raw = result_buffer.get();
  return Steps(
      Do([this, result_out = buffer_raw,
          proto_provider = std::move(proto_provider)]() mutable {
        content::WebContents* glic_contents = GetGlicContents();
        // Distinguish errors from the action and errors from rejecting
        // performAction by making the latter negative.
        std::string script = content::JsReplace(
            R"js(
                        (async () => {
                          try {
                            const res = await client.browser.performActions(
                              Uint8Array.fromBase64($1).buffer);
                            return new Uint8Array(res).toBase64();
                          } catch (err) {
                            return err.reason;
                          }
                        })();
                      )js",
            std::move(proto_provider).Run());
        *result_out = content::EvalJs(glic_contents, std::move(script));
      }),
      CheckExecuteActionsResult(std::move(result_buffer), expected_result));
}

MultiStep GlicActorUiTest::SendExecuteActions(
    std::optional<PerformActionsResultHandle>& out_result,
    ActionProtoProvider proto_provider) {
  return Steps(CheckResult(
      [this, &out_result,
       proto_provider = std::move(proto_provider)]() mutable {
        content::WebContents* glic_contents = GetGlicContents();
        std::string script = content::JsReplace(
            R"js(
          (() => {
            window._promises_held_by_test = window._promises_held_by_test || {};
            window._next_promise_id = (window._next_promise_id || 0) + 1;
            window._promises_held_by_test[window._next_promise_id] =
              (async () => {
                try {
                  const res = await client.browser.performActions(
                    Uint8Array.fromBase64($1).buffer);
                  return new Uint8Array(res).toBase64();
                } catch (err) {
                  return err.reason;
                }
              })();
            return window._next_promise_id;
          })();
        )js",
            std::move(proto_provider).Run());
        content::EvalJsResult result =
            content::EvalJs(glic_contents, std::move(script));
        if (!result.is_ok()) {
          return result.ExtractError();
        }
        out_result = PerformActionsResultHandle(result.ExtractInt());
        return std::string();
      },
      "", "Invoking performActions asynchronously failed."));
}

MultiStep GlicActorUiTest::CheckExecuteActionsResultHandle(
    std::optional<PerformActionsResultHandle>& promise_result,
    ExpectedErrorResult expected_result) {
  auto result_buffer = std::make_unique<std::optional<EvalJsResult>>();
  std::optional<EvalJsResult>* buffer_raw = result_buffer.get();

  return Steps(
      Do([this, &promise_result, result_out = buffer_raw]() mutable {
        content::WebContents* glic_contents = GetGlicContents();
        ASSERT_TRUE(promise_result.has_value());
        std::string script = content::JsReplace(
            R"js(
              (async () => {
                const promise = window._promises_held_by_test[$1];
                delete window._promises_held_by_test[$1];
                try {
                  return await promise;
                } catch (err) {
                  return err.reason;
                }
              })();
            )js",
            promise_result->value());
        *result_out = content::EvalJs(glic_contents, std::move(script));
      }),
      CheckExecuteActionsResult(std::move(result_buffer), expected_result));
}

MultiStep GlicActorUiTest::ExecuteInGlic(
    base::OnceCallback<void(content::WebContents*)> callback) {
  return Steps(Do([this, callback = std::move(callback)]() mutable {
    content::WebContents* glic_contents = GetGlicContents();
    std::move(callback).Run(glic_contents);
  }));
}

MultiStep GlicActorUiTest::CreateTask(
    actor::TaskId& out_task,
    std::string_view title,
    ExpectedCreateTaskResult expected_result) {
  constexpr std::string kSuccess = "<SUCCESS>";
  const std::string expected_result_string = std::visit(
      absl::Overload{
          [&](std::monostate) { return kSuccess; },
          [](mojom::CreateTaskErrorReason r) { return base::ToString(r); },
      },
      expected_result);

  auto result_buffer = std::make_unique<std::optional<EvalJsResult>>();
  std::optional<EvalJsResult>* buffer_raw = result_buffer.get();

  return Steps(
      Do([this, buffer_raw, title = std::string(title)]() {
        WebContents* glic_contents = GetGlicContents();
        EvalJsResult result = EvalJs(glic_contents, JsReplace(R"js(
                // Stub the navigation confirmation request handler to always
                // allow navigation.
                const handler = client.browser
                    .selectNavigationConfirmationRequestHandler?.();
                if (!window._navConfirmationSubscribed && handler) {
                  window._navConfirmationSubscribed = true;
                  handler.subscribe(req => req.onConfirmationDecision(
                      {response: {permissionGranted: true}}));
                }
                (async () => {
                  try {
                    const id = await client.browser.createTask({title: $1});
                    return id;
                  } catch (err) {
                    return -1 * err.reason;
                  }
                })();
              )js",
                                                              title));
        buffer_raw->emplace(result);
      }),
      CheckResult(
          [&, result_in = std::move(result_buffer)]() {
            EvalJsResult& result = result_in->value();
            int returned_int = result.ExtractInt();
            // Error codes are returned in the negative, since task IDs are
            // positive.
            if (returned_int < 0) {
              auto error_code =
                  static_cast<mojom::CreateTaskErrorReason>(-returned_int);
              return base::ToString(error_code);
            } else {
              out_task = actor::TaskId(result.ExtractInt());
              return kSuccess;
            }
          },
          expected_result_string));
}

MultiStep GlicActorUiTest::CreateTabAction(
    actor::TaskId& task_id,
    SessionID window_id,
    bool foreground,
    ExpectedErrorResult expected_result) {
  // Window_id is passed by value since tests currently only use one window so
  // this allows using browser()->GetSessionID(). Once tests are exercising
  // window creation though this will likely need to become a test-step
  // provided ref.
  auto create_tab_provider =
      base::BindLambdaForTesting([&task_id, window_id, foreground]() {
        Actions create_tab =
            actor::MakeCreateTab(window_id, foreground, task_id);
        return EncodeActionProto(create_tab);
      });
  return ExecuteAction(std::move(create_tab_provider),
                       std::move(expected_result));
}

MultiStep GlicActorUiTest::GetClientRect(ui::ElementIdentifier tab_id,
                                         std::string_view element_id,
                                         gfx::Rect& out_rect) {
  return Steps(InAnyContext(WithElement(tab_id, [element_id, &out_rect](
                                                    ui::TrackedElement* el) {
    const base::Value result =
        AsInstrumentedWebContents(el)->Evaluate(content::JsReplace(
            "() => "
            "document.getElementById($1).getBoundingClientRect().toJSON()",
            element_id));
    out_rect.SetRect(base::ClampRound(*result.GetDict().FindDouble("x")),
                     base::ClampRound(*result.GetDict().FindDouble("y")),
                     base::ClampRound(*result.GetDict().FindDouble("width")),
                     base::ClampRound(*result.GetDict().FindDouble("height")));
  })));
}

MultiStep GlicActorUiTest::ClickAction(std::string_view label,
                                       ClickType click_type,
                                       ClickCount click_count,
                                       actor::TaskId& task_id,
                                       TabHandle& tab_handle,
                                       ExpectedErrorResult expected_result) {
  auto click_provider = base::BindLambdaForTesting(
      [this, &task_id, &tab_handle, label, click_type, click_count]() {
        int32_t node_id = SearchAnnotatedPageContent(label);
        RenderFrameHost* frame =
            tab_handle.Get()->GetContents()->GetPrimaryMainFrame();
        Actions action =
            actor::MakeClick(*frame, node_id, click_type, click_count, task_id);
        return EncodeActionProto(action);
      });
  return ExecuteAction(std::move(click_provider), std::move(expected_result));
}

MultiStep GlicActorUiTest::ClickAction(std::string_view label,
                                       ClickType click_type,
                                       ClickCount click_count,
                                       ExpectedErrorResult expected_result) {
  return ClickAction(label, click_type, click_count, task_id_, tab_handle_,
                     std::move(expected_result));
}

MultiStep GlicActorUiTest::ClickAction(const gfx::Point& coordinate,
                                       ClickType click_type,
                                       ClickCount click_count,
                                       actor::TaskId& task_id,
                                       TabHandle& tab_handle,
                                       ExpectedErrorResult expected_result) {
  auto click_provider = base::BindLambdaForTesting(
      [&task_id, &tab_handle, coordinate, click_type, click_count]() {
        Actions action = actor::MakeClick(tab_handle, coordinate, click_type,
                                          click_count, task_id);
        return EncodeActionProto(action);
      });
  return ExecuteAction(std::move(click_provider), std::move(expected_result));
}

MultiStep GlicActorUiTest::ClickAction(const gfx::Point& coordinate,
                                       ClickType click_type,
                                       ClickCount click_count,
                                       ExpectedErrorResult expected_result) {
  return ClickAction(coordinate, click_type, click_count, task_id_, tab_handle_,
                     std::move(expected_result));
}

MultiStep GlicActorUiTest::ClickAction(const gfx::Point* coordinate,
                                       ClickType click_type,
                                       ClickCount click_count,
                                       ExpectedErrorResult expected_result) {
  auto click_provider =
      base::BindLambdaForTesting([this, coordinate, click_type, click_count]() {
        Actions action = actor::MakeClick(tab_handle_, *coordinate, click_type,
                                          click_count, task_id_);
        return EncodeActionProto(action);
      });
  return ExecuteAction(std::move(click_provider), std::move(expected_result));
}

MultiStep GlicActorUiTest::NavigateAction(GURL url,
                                          actor::TaskId& task_id,
                                          tabs::TabHandle& tab_handle,
                                          ExpectedErrorResult expected_result) {
  auto navigate_provider =
      base::BindLambdaForTesting([&task_id, &tab_handle, url]() {
        optimization_guide::proto::Actions action =
            actor::MakeNavigate(tab_handle, url.spec(), task_id);
        return EncodeActionProto(action);
      });
  return ExecuteAction(std::move(navigate_provider),
                       std::move(expected_result));
}

MultiStep GlicActorUiTest::NavigateAction(GURL url,
                                          ExpectedErrorResult expected_result) {
  return NavigateAction(url, task_id_, tab_handle_, std::move(expected_result));
}

MultiStep GlicActorUiTest::StartActorTaskInNewTab(
    const GURL& task_url,
    ui::ElementIdentifier new_tab_id,
    bool open_in_foreground) {
  return Steps(
      // clang-format off
      Do([this, new_tab_id]() {
        browser_test_impl().AddInstrumentedWebContents(
            WebContentsInteractionTestUtil::ForNextTabInAnyBrowser(new_tab_id));
      }),
      CreateTask(task_id_, ""),
      CreateTabAction(task_id_,
                      browser()->GetSessionID(),
                      /*foreground=*/open_in_foreground),
      InAnyContext(WaitForWebContentsReady(new_tab_id)),
      InAnyContext(WithElement(new_tab_id, [this](ui::TrackedElement* el) {
        content::WebContents* new_tab_contents =
            AsInstrumentedWebContents(el)->web_contents();
        TabInterface* tab = TabInterface::GetFromContents(new_tab_contents);
        CHECK(tab);
        tab_handle_ = tab->GetHandle();
      })),
      NavigateAction(task_url,
                     task_id_,
                     tab_handle_),
      InAnyContext(WaitForWebContentsReady(new_tab_id, task_url))
      // clang-format on
  );
}

MultiStep GlicActorUiTest::RoundTrip() {
  return Steps(Do(
      [this]() { ASSERT_TRUE(content::ExecJs(GetGlicContents(), "true;")); }));
}

MultiStep GlicActorUiTest::StopActorTask() {
  return StopActorTask(task_id_);
}

MultiStep GlicActorUiTest::StopActorTask(actor::TaskId& task_id) {
  return Steps(Do([this, &task_id]() {
                 content::WebContents* glic_contents = GetGlicContents();
                 std::string script = content::JsReplace(
                     "client.browser.stopActorTask($1);", task_id.value());
                 ASSERT_TRUE(content::ExecJs(glic_contents, script));
               }),
               RoundTrip());
}

MultiStep GlicActorUiTest::PauseActorTask() {
  return Steps(Do([this, &task_id = task_id_, &tab_handle = tab_handle_]() {
                 content::WebContents* glic_contents = GetGlicContents();
                 std::string script = content::JsReplace(
                     "client.browser.pauseActorTask($1, /* pauseReason= "
                     "*/0, /* tabId= */'$2');",
                     task_id.value(), tab_handle.raw_value());
                 ASSERT_TRUE(content::ExecJs(glic_contents, script));
               }),
               RoundTrip());
}

MultiStep GlicActorUiTest::ResumeActorTask(
    base::DictValue context_options,
    ExpectedResumeResult expected_result) {
  static constexpr std::string_view kFailureString = "<Failure>";

  const std::string expected_result_string = std::visit(
      absl::Overload{
          [](std::monostate) {
            return base::ToString(actor::mojom::ActionResultCode::kOk);
          },
          [](actor::mojom::ActionResultCode r) { return base::ToString(r); },
          [](bool r) {
            return r ? base::ToString(actor::mojom::ActionResultCode::kOk)
                     : std::string(kFailureString);
          },
      },
      expected_result);

  return Steps(Do([this, &task_id = task_id_,
                   context_options = std::move(context_options),
                   expected_result_string]() mutable {
    content::WebContents* glic_contents = GetGlicContents();
    std::string script = content::JsReplace(
        R"js(
                (async () => {
                  try {
                    const res = await client.browser.resumeActorTask($1, $2);
                    return res.actionResult;
                  } catch (err) {
                    return false;
                  }
                })();
        )js",
        task_id.value(), std::move(context_options));

    auto res = content::EvalJs(glic_contents, script);

    std::string actual_result_string;
    if (res.is_bool()) {
      actual_result_string =
          res.ExtractBool()
              ? base::ToString(actor::mojom::ActionResultCode::kOk)
              : std::string(kFailureString);
    } else {
      auto result_enum =
          static_cast<actor::mojom::ActionResultCode>(res.ExtractInt());
      EXPECT_TRUE(actor::mojom::IsKnownEnumValue(result_enum));
      actual_result_string = base::ToString(result_enum);
    }

    EXPECT_EQ(actual_result_string, expected_result_string);
  }));
}

MultiStep GlicActorUiTest::InterruptActorTask() {
  return Steps(Do([this, &task_id = task_id_]() {
                 content::WebContents* glic_contents = GetGlicContents();
                 std::string script = content::JsReplace(
                     "client.browser.interruptActorTask($1);", task_id.value());
                 ASSERT_TRUE(content::ExecJs(glic_contents, script));
               }),
               RoundTrip());
}

MultiStep GlicActorUiTest::UninterruptActorTask() {
  return Steps(Do([this, &task_id = task_id_]() {
                 content::WebContents* glic_contents = GetGlicContents();
                 std::string script = content::JsReplace(
                     "client.browser.uninterruptActorTask($1);",
                     task_id.value());
                 ASSERT_TRUE(content::ExecJs(glic_contents, script));
               }),
               RoundTrip());
}

MultiStep GlicActorUiTest::WaitForActorTaskState(
    mojom::ActorTaskState expected_state) {
  // WaitForActorTaskState doesn't reliably check the stopped state, since the
  // observable may have already been deleted.
  // Use PrepareForStopStateChange/WaitForActorTaskStateChangeToStopped instead.
  EXPECT_NE(expected_state, mojom::ActorTaskState::kStopped);

  return Steps(Do([this, &task_id = task_id_, expected_state]() {
    content::WebContents* glic_contents = GetGlicContents();
    std::string script = content::JsReplace(
        R"js(
              client.browser.getActorTaskState($1).waitUntil((state) => {
                return state == $2;
              });
              )js",
        task_id.value(), std::to_underlying(expected_state));
    ASSERT_TRUE(content::ExecJs(glic_contents, script));
  }));
}

MultiStep GlicActorUiTest::StopActorTaskAndWait(actor::TaskId& task_id) {
  // clang-format off
  return Steps(
    PrepareForStopStateChange(task_id),
    StopActorTask(task_id),
    WaitForActorTaskStateChangeToStopped()
  );
  // clang-format on
}

MultiStep GlicActorUiTest::PrepareForStopStateChange(actor::TaskId& task_id) {
  return Steps(Do([this, &task_id]() {
    content::WebContents* glic_contents = GetGlicContents();
    std::string script = content::JsReplace(
        "window.taskStateObs = "
        "client.browser.getActorTaskState($1);",
        task_id.value());
    ASSERT_TRUE(content::ExecJs(glic_contents, script));
  }));
}

MultiStep GlicActorUiTest::WaitForActorTaskStateChangeToStopped() {
  return Steps(Do([this]() {
    content::WebContents* glic_contents = GetGlicContents();
    std::string script = content::JsReplace(
        R"js(
          window.taskStateObs.waitUntil((state) => {
            return state == $1;
          });
        )js",
        std::to_underlying(mojom::ActorTaskState::kStopped));
    ASSERT_TRUE(content::ExecJs(glic_contents, script));
  }));
}

MultiStep GlicActorUiTest::ActivateTaskTab() {
  return Steps(Do([this, &tab_handle = tab_handle_]() {
                 content::WebContents* glic_contents = GetGlicContents();
                 std::string script =
                     content::JsReplace("client.browser.activateTab('$1');",
                                        tab_handle.raw_value());
                 ASSERT_TRUE(content::ExecJs(glic_contents, script));
               }),
               RoundTrip());
}

MultiStep GlicActorUiTest::WaitForTaskTabForeground(bool expected_foreground) {
  return Steps(Do([this, &tab_handle = tab_handle_, expected_foreground]() {
    content::WebContents* glic_contents = GetGlicContents();
    std::string script = content::JsReplace(
        R"js(
            client.browser.getTabById('$1').waitUntil((tabData) => {
              return tabData.isActiveInWindow == $2;
            });
            )js",
        tab_handle.raw_value(), expected_foreground);
    ASSERT_TRUE(content::ExecJs(glic_contents, script));
  }));
}

GlicActorUiTest::ActionProtoProvider GlicActorUiTest::ArbitraryStringProvider(
    std::string_view str) {
  return base::BindLambdaForTesting([str]() { return std::string(str); });
}

base::DictValue GlicActorUiTest::UpdatedContextOptions() {
  return base::DictValue()
      .Set("annotatedPageContent", true)
#if BUILDFLAG(IS_LINUX)
      // TODO(https://crbug.com/40191775): Tests on Linux aren't producing
      // graphical output so requesting a screenshot hangs forever.
      .Set("viewportScreenshot", false);
#else
      .Set("viewportScreenshot", true);
#endif
}

MultiStep GlicActorUiTest::InitializeWithOpenGlicWindow() {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCurrentActiveTabId);

  // Navigate to ensure the initial tab has some valid content loaded that the
  // Glic window can observe.
  const GURL start_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");

  // Capture Tab 0's Glic instance upfront before subsequent user-initiated tabs
  // can daisy-chain a second instance (e.g. under
  // --disable-field-trial-config).
  return Steps(InstrumentTab(kCurrentActiveTabId),
               NavigateWebContents(kCurrentActiveTabId, start_url),
               OpenGlicSidePanel(/*instrument=*/false), Do([this]() {
                 auto* tab = GetTabListInterface()->GetActiveTab();
                 auto* instance = tab ? GetInstanceForTab(tab) : nullptr;
                 CHECK(instance);
                 glic_instance_id_ = instance->id();
               }));
}

MultiStep GlicActorUiTest::GetPageContextForActorTab() {
  return Steps(Do([&]() {
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);

    auto options = mojom::TabContextOptions::New();
    options->annotated_page_content = true;
    options->viewport_screenshot = include_screenshot_;
    // TODO (crbug.com/458415347): Look into replacing GetContextFromActorForTab
    // with an AKS::RequestActorSurfaceObservation
    EXPECT_NE(tab_handle_, TabHandle::Null())
        << "GetPageContextForActorTab must be called after starting a task in "
           "a tab, e.g. using StartActorTaskInNewTab";
    GetActorGlicInstance()
        ->host()
        .GetSharingManagerInternal()
        .GetContextForActorFromTab(
            tab_handle_, *options.get(),
            base::BindLambdaForTesting([&](GlicGetContextResult result) {
              if (result.has_value()) {
                mojo_base::ProtoWrapper& serialized_apc =
                    *result.value()
                         ->get_tab_context()
                         ->annotated_page_data->annotated_page_content;
                viewport_screenshot_ = std::move(
                    result.value()->get_tab_context()->viewport_screenshot);
                annotated_page_content_ =
                    std::make_unique<AnnotatedPageContent>(
                        serialized_apc.As<AnnotatedPageContent>().value());
                actor::ActorTabData* tab_data = actor::ActorTabData::From(
                    actor::ActorSurfaceHandle::From(tab_handle_));
                if (tab_data) {
                  tab_data->DidObserveContent(*annotated_page_content_,
                                              actor::ApcSource::kActor);
                }
              }
              run_loop.Quit();
            }));

    run_loop.Run();
  }));
}

MultiStep GlicActorUiTest::CheckIsActingOnTab(ui::ElementIdentifier tab,
                                              bool expected) {
  return InAnyContext(CheckElement(
      tab,
      [](ui::TrackedElement* el) {
        content::WebContents* tab_contents =
            AsInstrumentedWebContents(el)->web_contents();
        auto* actor_service =
            actor::ActorKeyedService::Get(tab_contents->GetBrowserContext());
        return actor_service &&
               actor_service->IsActiveOnTab(
                   *tabs::TabInterface::GetFromContents(tab_contents));
      },
      expected));
}

MultiStep GlicActorUiTest::CheckHasTaskForTab(ui::ElementIdentifier tab,
                                              bool expected) {
  return InAnyContext(CheckElement(
      tab,
      [](ui::TrackedElement* el) {
        content::WebContents* tab_contents =
            AsInstrumentedWebContents(el)->web_contents();
        auto* actor_service =
            actor::ActorKeyedService::Get(tab_contents->GetBrowserContext());
        return actor_service &&
               actor_service->GetTaskFromActorSurface(
                   actor::ActorSurfaceHandle::From(tab_contents));
      },
      expected));
}

MultiStep GlicActorUiTest::CheckIsWebContentsCaptured(ui::ElementIdentifier tab,
                                                      bool expected) {
  return InAnyContext(CheckElement(
      tab,
      [](ui::TrackedElement* el) {
        content::WebContents* tab_contents =
            AsInstrumentedWebContents(el)->web_contents();
        return tab_contents->IsBeingCaptured();
      },
      expected));
}

MultiStep GlicActorUiTest::CheckActorTaskState(actor::TaskId& task_id,
                                               actor::ActorTask::State state) {
  // clang-format off
  auto steps = Steps(
    CheckResult(
      [&]() { return actor_service()->GetTask(task_id); },
      testing::NotNull()
    ),
    CheckResult(
      [&]() { return actor_service()->GetTask(task_id)->GetState(); },
      state
    )
  );
  // clang-format on
  return steps;
}

MultiStep GlicActorUiTest::WaitForFrameSubmitted(ui::ElementIdentifier tab) {
  return InAnyContext(WithElement(tab, [](::ui::TrackedElement* el) {
    auto* const owner = el->AsA<TrackedElementWebContents>()->owner();
    content::RenderFrameSubmissionObserver waiter(owner->web_contents());
    waiter.WaitForAnyFrameSubmission();
  }));
}

const std::optional<ActionsResult>& GlicActorUiTest::last_execution_result()
    const {
  return last_execution_result_;
}

MultiStep GlicActorUiTest::CheckExecuteActionsResult(
    std::unique_ptr<std::optional<EvalJsResult>> result_buffer,
    ExpectedErrorResult expected_result) {
  static constexpr std::string_view kSuccessString = "<Success>";

  const std::string expected_result_string = std::visit(
      absl::Overload{
          [](std::monostate) { return std::string(kSuccessString); },
          [](actor::mojom::ActionResultCode r) {
            EXPECT_FALSE(actor::IsOk(r));
            return base::ToString(r);
          },
          [](mojom::PerformActionsErrorReason r) { return base::ToString(r); },
      },
      expected_result);
  return Steps(CheckResult(
      [eval_js_result_in = std::move(result_buffer),
       actions_result_out = &last_execution_result_]() mutable {
        CHECK(eval_js_result_in->has_value());
        EvalJsResult eval_js_result = eval_js_result_in->value();
        if (eval_js_result.is_string()) {
          auto actions_result =
              DecodeActionsResultProto(eval_js_result.ExtractString());
          if (!actions_result) {
            return base::ToString(
                mojom::PerformActionsErrorReason::kInvalidProto);
          }
          std::optional<int> result = actions_result->action_result();
          *actions_result_out = actions_result;
          auto result_enum =
              static_cast<actor::mojom::ActionResultCode>(*result);
          if (result_enum == actor::mojom::ActionResultCode::kOk) {
            return std::string(kSuccessString);
          }
          EXPECT_TRUE(actor::mojom::IsKnownEnumValue(result_enum));
          return base::ToString(result_enum);
        } else {
          auto result_enum = static_cast<mojom::PerformActionsErrorReason>(
              eval_js_result.ExtractInt());
          EXPECT_TRUE(mojom::IsKnownEnumValue(result_enum));
          return base::ToString(result_enum);
        }
      },
      expected_result_string, "CheckExecuteActionsResult"));
}

int32_t GlicActorUiTest::SearchAnnotatedPageContent(std::string_view label) {
  CHECK(annotated_page_content_)
      << "An observation must be made with GetPageContextForActorTab "
         "before searching annotated page content.";

  // Traverse the APC in depth-first preorder, returning the first node that
  // matches the given label.
  std::stack<const ContentNode*> nodes;
  nodes.push(&annotated_page_content_->root_node());

  while (!nodes.empty()) {
    const ContentNode* current = nodes.top();
    nodes.pop();

    if (current->content_attributes().label() == label) {
      return current->content_attributes().common_ancestor_dom_node_id();
    }

    for (const auto& child : current->children_nodes()) {
      nodes.push(&child);
    }
  }

  // Tests must pass a label that matches one of the content nodes.
  NOTREACHED() << "Label [" << label << "] not found in page.";
}

}  // namespace glic::test
