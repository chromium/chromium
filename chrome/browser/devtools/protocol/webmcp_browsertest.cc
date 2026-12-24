// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/run_until.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "components/actor/core/actor_features.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"

#if (!BUILDFLAG(IS_ANDROID))
namespace {
class TestDevToolsClient : public ::content::DevToolsAgentHostClient {
 public:
  TestDevToolsClient() = default;
  ~TestDevToolsClient() override { Detach(); }

  void WaitForInvokedEvent() {
    ASSERT_TRUE(
        base::test::RunUntil([this]() { return !invoked_events_.empty(); }));
  }

  void WaitForRespondedEvent() {
    ASSERT_TRUE(
        base::test::RunUntil([this]() { return !responded_events_.empty(); }));
  }

  void AttachToAndEnableWebMCP(
      scoped_refptr<content::DevToolsAgentHost> agent_host) {
    agent_host_ = agent_host;
    agent_host_->AttachClient(this);

    const std::string enable_message =
        R"JSON({"id": 1, "method": "WebMCP.enable"})JSON";
    agent_host_->DispatchProtocolMessage(this,
                                         base::as_byte_span(enable_message));
  }

  void Detach() {
    if (agent_host_) {
      agent_host_->DetachClient(this);
      agent_host_ = nullptr;
    }
  }

  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    std::string_view message_str(reinterpret_cast<const char*>(message.data()),
                                 message.size());
    std::optional<base::Value> parsed = base::test::ParseJson(message_str);
    if (!parsed || !parsed->is_dict()) {
      return;
    }

    const base::DictValue& dict = parsed->GetDict();

    const std::string* method = dict.FindString("method");
    if (!method) {
      return;
    }

    if (*method == "WebMCP.toolInvoked") {
      invoked_events_.push_back(std::move(*parsed));
    } else if (*method == "WebMCP.toolResponded") {
      responded_events_.push_back(std::move(*parsed));
    }
  }

  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {}

  const std::vector<base::Value>& invoked_events() const {
    return invoked_events_;
  }
  const std::vector<base::Value>& responded_events() const {
    return responded_events_;
  }

 private:
  scoped_refptr<content::DevToolsAgentHost> agent_host_;
  std::vector<base::Value> invoked_events_;
  std::vector<base::Value> responded_events_;
};

// Checks that `invoked_event` is a `toolInvoked` event for the registered tool
// named `tool_name`, with `input`. Returns the event's invocation ID, or an
// empty string if it has none.
std::string CheckToolInvokedEvent(const base::Value& invoked_event,
                                  std::string_view tool_name,
                                  std::string_view input) {
  const base::DictValue* params = invoked_event.GetDict().FindDict("params");
  if (!params) {
    ADD_FAILURE() << "toolInvoked has no params";
    return std::string();
  }
  EXPECT_THAT(params->FindStr("toolName"), testing::Optional(tool_name));
  std::optional<std::string_view> tool_id = params->FindStr("toolId");
  EXPECT_TRUE(tool_id && !tool_id->empty());
  EXPECT_THAT(params->FindStr("input"), testing::Optional(input));
  return std::string(params->FindStr("invocationId").value_or(""));
}

// Checks that `responded_event` is a `toolResponded` event for
// `invocation_id`, with `status`. Returns the event's params, or null if it has
// none.
const base::DictValue* CheckToolRespondedEvent(
    const base::Value& responded_event,
    std::string_view invocation_id,
    std::string_view status) {
  const base::DictValue* params = responded_event.GetDict().FindDict("params");
  if (!params) {
    ADD_FAILURE() << "toolResponded has no params";
    return nullptr;
  }
  EXPECT_THAT(params->FindStr("invocationId"),
              testing::Optional(invocation_id));
  EXPECT_THAT(params->FindStr("status"), testing::Optional(status));
  return params;
}

class DevToolsScriptToolTest : public actor::ActorToolsTest,
                               public testing::WithParamInterface<bool> {
 public:
  DevToolsScriptToolTest() {
    // `kWebMCPv2` for `window.toolManager`, which actor/script_tool.html uses.
    std::vector<base::test::FeatureRef> enabled_features = {
        blink::features::kWebMCP, blink::features::kWebMCPv2,
        actor::kGlicActorEnableScriptTools};
    std::vector<base::test::FeatureRef> disabled_features;

    if (GetParam()) {
      enabled_features.push_back(::features::kBackForwardCache);
    } else {
      disabled_features.push_back(::features::kBackForwardCache);
    }

    features_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    actor::ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  struct ToolResult {
    actor::mojom::ActionResultPtr action_result;
    actor::mojom::ScriptToolResponsePtr response;
  };

  ToolResult RunScriptTool(std::unique_ptr<actor::ToolRequest> action) {
    actor::ActResultFuture result;
    actor_task().Act(actor::ToRequestList(std::move(action)),
                     result.GetCallback());
    ExpectOkResult(result);

    const auto& action_results = result.Get();
    EXPECT_EQ(action_results.size(), 1u);
    const auto& act_result =
        action_results.at(0).tool_result.deprecated_action_result();
    EXPECT_TRUE(act_result);
    actor::mojom::ActionResultPtr action_result = act_result->Clone();
    actor::mojom::ScriptToolResponsePtr response =
        std::move(action_result->script_tool_response);
    EXPECT_TRUE(response);
    return {std::move(action_result), std::move(response)};
  }

 private:
  base::test::ScopedFeatureList features_;
};
}  // namespace

IN_PROC_BROWSER_TEST_P(DevToolsScriptToolTest, EmitsCdpEvents) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/script_tool.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TestDevToolsClient client;
  client.AttachToAndEnableWebMCP(
      content::DevToolsAgentHost::GetOrCreateFor(web_contents()));

  const std::string input_arguments = R"JSON({"text": "test_input"})JSON";
  auto action =
      actor::MakeScriptToolRequest(*main_frame(), "echo", input_arguments);
  auto [action_result, response] = RunScriptTool(std::move(action));

  // The tool's result, a string, as the JSON that the tool's document reports.
  EXPECT_EQ(response->result, R"("test_input")");

  client.WaitForInvokedEvent();
  ASSERT_EQ(client.invoked_events().size(), 1u);
  const std::string invocation_id = CheckToolInvokedEvent(
      client.invoked_events()[0], "echo", input_arguments);
  ASSERT_FALSE(invocation_id.empty());

  client.WaitForRespondedEvent();
  ASSERT_EQ(client.responded_events().size(), 1u);
  CheckToolRespondedEvent(client.responded_events()[0], invocation_id,
                          "Completed");

  client.Detach();
}

// A tool invocation that fails in the renderer emits `toolInvoked`, then
// `toolResponded` with the error.
IN_PROC_BROWSER_TEST_P(DevToolsScriptToolTest,
                       EmitsCdpEventsOnRendererFailure) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/script_tool.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TestDevToolsClient client;
  client.AttachToAndEnableWebMCP(
      content::DevToolsAgentHost::GetOrCreateFor(web_contents()));

  // Input that isn't a JSON object fails in the renderer.
  const std::string input_arguments = "5";
  auto action =
      actor::MakeScriptToolRequest(*main_frame(), "echo", input_arguments);
  actor::ActResultFuture result;
  actor_task().Act(actor::ToRequestList(std::move(action)),
                   result.GetCallback());
  ExpectErrorResult(
      result, actor::mojom::ActionResultCode::kScriptToolInvalidInputArguments);

  client.WaitForInvokedEvent();
  ASSERT_EQ(client.invoked_events().size(), 1u);
  const std::string invocation_id = CheckToolInvokedEvent(
      client.invoked_events()[0], "echo", input_arguments);
  ASSERT_FALSE(invocation_id.empty());

  client.WaitForRespondedEvent();
  ASSERT_EQ(client.responded_events().size(), 1u);
  const base::DictValue* responded_params = CheckToolRespondedEvent(
      client.responded_events()[0], invocation_id, "Error");
  ASSERT_TRUE(responded_params);
  EXPECT_THAT(
      responded_params->FindStr("errorText"),
      testing::Optional(std::string_view("Failed to parse input arguments")));

  client.Detach();
}

// The browser rejects an actor request for a tool name that the document
// doesn't expose to browser-hosted agents before it reaches the renderer, so it
// doesn't emit CDP events.
// TODO(crbug.com/600127153): Send the events from the browser.
IN_PROC_BROWSER_TEST_P(DevToolsScriptToolTest, NoCdpEventsForUnknownToolName) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/script_tool.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TestDevToolsClient client;
  client.AttachToAndEnableWebMCP(
      content::DevToolsAgentHost::GetOrCreateFor(web_contents()));

  auto action = actor::MakeScriptToolRequest(
      *main_frame(), "invalid", R"JSON({"text": "test_input"})JSON");
  actor::ActResultFuture result;
  actor_task().Act(actor::ToRequestList(std::move(action)),
                   result.GetCallback());
  ExpectErrorResult(result,
                    actor::mojom::ActionResultCode::kScriptToolInvalidName);

  EXPECT_TRUE(client.invoked_events().empty());
  EXPECT_TRUE(client.responded_events().empty());

  client.Detach();
}

// Like `NoCdpEventsForUnknownToolName`, for an actor request pinned to the ID
// of a tool that is no longer registered.
// TODO(crbug.com/600127153): Send the events from the browser.
IN_PROC_BROWSER_TEST_P(DevToolsScriptToolTest,
                       NoCdpEventsForUnregisteredToolId) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/script_tool.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    window.controller = new AbortController();
    document.modelContext.registerTool({
      execute: async () => 'original',
      name: 'swapped_tool',
      description: 'the original tool',
    }, {signal: window.controller.signal});
  )"));

  // Pin the action to the original tool's ID by observing the page, then
  // replace the tool before the action runs.
  GetPageApc();
  auto action =
      actor::MakeScriptToolRequest(*main_frame(), "swapped_tool", "{}");
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    window.controller.abort();
    document.modelContext.registerTool({
      execute: async () => 'replacement',
      name: 'swapped_tool',
      description: 'a different tool that reused the name',
    });
  )"));

  TestDevToolsClient client;
  client.AttachToAndEnableWebMCP(
      content::DevToolsAgentHost::GetOrCreateFor(web_contents()));

  actor::ActResultFuture result;
  actor_task().Act(actor::ToRequestList(std::move(action)),
                   result.GetCallback());
  ExpectErrorResult(result,
                    actor::mojom::ActionResultCode::kScriptToolInvalidName);

  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "The tool is no longer registered.");
  EXPECT_TRUE(client.invoked_events().empty());
  EXPECT_TRUE(client.responded_events().empty());

  client.Detach();
}

IN_PROC_BROWSER_TEST_P(DevToolsScriptToolTest, EmitsCdpEventsDeclarativeTool) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/declarative_script_tool.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TestDevToolsClient client;
  client.AttachToAndEnableWebMCP(
      content::DevToolsAgentHost::GetOrCreateFor(web_contents()));

  const std::string declarative_input =
      R"JSON(
        {
          "text": "text #1",
          "text2": "text #2",
          "select": "Option 2"
        }
      )JSON";
  auto action = actor::MakeScriptToolRequest(*main_frame(), "declarative_tool",
                                             declarative_input);
  auto [action_result, response] = RunScriptTool(std::move(action));

  client.WaitForInvokedEvent();
  ASSERT_EQ(client.invoked_events().size(), 1u);
  const base::DictValue& invoked_event = client.invoked_events()[0].GetDict();
  const base::DictValue* invoked_params = invoked_event.FindDict("params");
  ASSERT_TRUE(invoked_params);
  const std::string* tool_name = invoked_params->FindString("toolName");
  ASSERT_TRUE(tool_name);
  EXPECT_EQ(*tool_name, "declarative_tool");
  const std::string* input = invoked_params->FindString("input");
  ASSERT_TRUE(input);
  // Compare parsed JSON to ignore whitespace differences
  std::optional<base::Value> parsed_input = base::test::ParseJson(*input);
  std::optional<base::Value> parsed_expected_input =
      base::test::ParseJson(declarative_input);
  ASSERT_TRUE(parsed_input);
  ASSERT_TRUE(parsed_expected_input);
  EXPECT_EQ(*parsed_input, *parsed_expected_input);
  const std::string* invocation_id = invoked_params->FindString("invocationId");
  ASSERT_TRUE(invocation_id);

  client.WaitForRespondedEvent();
  ASSERT_EQ(client.responded_events().size(), 1u);
  const base::DictValue& responded_event =
      client.responded_events()[0].GetDict();
  const base::DictValue* responded_params = responded_event.FindDict("params");
  ASSERT_TRUE(responded_params);
  const std::string* responded_invocation_id =
      responded_params->FindString("invocationId");
  ASSERT_TRUE(responded_invocation_id);
  EXPECT_EQ(*responded_invocation_id, *invocation_id);
  const std::string* status = responded_params->FindString("status");
  ASSERT_TRUE(status);
  EXPECT_EQ(*status, "Completed");

  client.Detach();
}

IN_PROC_BROWSER_TEST_P(DevToolsScriptToolTest,
                       EmitsCdpEventsDeclarativeToolCrossDocument) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/declarative_script_tool_cross_document.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TestDevToolsClient client;
  client.AttachToAndEnableWebMCP(
      content::DevToolsAgentHost::GetOrCreateFor(web_contents()));

  const std::string declarative_input =
      R"JSON(
        {
          "echo": "hello world"
        }
      )JSON";
  auto action = actor::MakeScriptToolRequest(*main_frame(), "declarative_tool",
                                             declarative_input);

  auto [action_result, response] = RunScriptTool(std::move(action));
  ASSERT_TRUE(response);
  EXPECT_EQ(response->input_arguments, declarative_input);
  EXPECT_EQ(response->tool->name, "declarative_tool");

  client.WaitForInvokedEvent();
  ASSERT_EQ(client.invoked_events().size(), 1u);
  const base::DictValue& invoked_event = client.invoked_events()[0].GetDict();
  const base::DictValue* invoked_params = invoked_event.FindDict("params");
  ASSERT_TRUE(invoked_params);
  const std::string* tool_name = invoked_params->FindString("toolName");
  ASSERT_TRUE(tool_name);
  EXPECT_EQ(*tool_name, "declarative_tool");
  const std::string* input = invoked_params->FindString("input");
  ASSERT_TRUE(input);
  EXPECT_EQ(*input, declarative_input);
  const std::string* invocation_id = invoked_params->FindString("invocationId");
  ASSERT_TRUE(invocation_id);

  // Wait for the toolResponded event instead of asserting it doesn't exist.
  client.WaitForRespondedEvent();
  ASSERT_EQ(client.responded_events().size(), 1u);
  const base::DictValue& responded_event =
      client.responded_events()[0].GetDict();
  const base::DictValue* responded_params = responded_event.FindDict("params");
  ASSERT_TRUE(responded_params);
  const std::string* responded_invocation_id =
      responded_params->FindString("invocationId");
  ASSERT_TRUE(responded_invocation_id);
  EXPECT_EQ(*responded_invocation_id, *invocation_id);
  const std::string* status = responded_params->FindString("status");
  ASSERT_TRUE(status);
  EXPECT_EQ(*status, "Completed");

  client.Detach();
}

INSTANTIATE_TEST_SUITE_P(All,
                         DevToolsScriptToolTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "BFCacheEnabled"
                                             : "BFCacheDisabled";
                         });

#endif  // !BUILDFLAG(IS_ANDROID)
