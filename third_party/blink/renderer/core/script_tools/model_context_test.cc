// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/model_context.h"

#include <algorithm>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/model_context.mojom-blink.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_transfer_token.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-blink.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/validation_message_client.h"
#include "third_party/blink/renderer/core/script_tools/dom_model_context.h"
#include "third_party/blink/renderer/core/script_tools/model_context_supplement.h"
#include "third_party/blink/renderer/core/script_tools/script_tool_types.h"
#include "third_party/blink/renderer/core/script_tools/tool_schema.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/base_hash_traits.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

// Tools are keyed by their (non-web-exposed) id rather than by name, but it's
// much more readable for tests to refer to them by name. Resolves a registered
// tool's name to its id.
ScriptToolToken ToolIdFor(ModelContext* model_context, const String& name) {
  std::optional<ScriptToolToken> tool_id =
      model_context->FindNaturalLanguageTool(
          *mojom::blink::ScriptToolSelector::NewName(name));
  CHECK(tool_id) << "No registered tool named " << name;
  return *tool_id;
}

// Executes the tool with `tool_id`, ignoring its natural language properties.
bool ExecuteToolById(ModelContext* model_context,
                     ToolInvocationToken invocation_id,
                     const ScriptToolToken& tool_id,
                     const String& input_arguments,
                     ScriptToolExecutedCallback callback) {
  return model_context->ExecuteNaturalLanguageTool(
      invocation_id, tool_id, input_arguments,
      base::IgnoreArgs<mojom::blink::NaturalLanguagePropertiesPtr>(
          std::move(callback)));
}

class MockScriptToolHost : public mojom::blink::ScriptToolHost {
 public:
  explicit MockScriptToolHost() = default;

  void Bind(mojo::ScopedMessagePipeHandle pipe) {
    receiver_.Bind(
        mojo::PendingReceiver<mojom::blink::ScriptToolHost>(std::move(pipe)));
  }

  void PauseExecution() override {
    pause_called_ = true;
    if (run_loop_) {
      run_loop_->Quit();
    }
  }

  bool pause_called() const { return pause_called_; }
  void set_run_loop(base::RunLoop* run_loop) { run_loop_ = run_loop; }

 private:
  mojo::Receiver<mojom::blink::ScriptToolHost> receiver_{this};
  bool pause_called_ = false;
  raw_ptr<base::RunLoop, DanglingUntriaged> run_loop_ = nullptr;
};

class MockModelContextHost : public mojom::blink::ModelContextHost {
 public:
  explicit MockModelContextHost() = default;

  void Bind(mojo::ScopedInterfaceEndpointHandle handle) {
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<mojom::blink::ModelContextHost>(
            std::move(handle)));
  }

  bool is_bound() const { return receiver_.is_bound(); }

  void BindModelContext(
      mojo::PendingAssociatedRemote<mojom::blink::ModelContext> model_context)
      override {
    model_context_.Bind(std::move(model_context));
  }

  // Returns the id of the registered tool named `name`, which, unlike
  // `ToolIdFor()`, finds tools without natural language properties too.
  ScriptToolToken RegisteredToolId(const String& name) const {
    for (const auto& [tool_id, tool_name] : tool_names_by_id_) {
      if (tool_name == name) {
        return tool_id;
      }
    }
    NOTREACHED() << "No registered tool named " << name;
  }

  void RegisterScriptTool(
      mojom::blink::ScriptToolPtr tool,
      const Vector<scoped_refptr<const SecurityOrigin>>& exposed_origins,
      mojom::blink::CompositionUnderAncestorsPtr composition_under_ancestors,
      RegisterScriptToolCallback callback) override {
    tool_names_by_id_.insert(*tool->tool_id, tool->name);
    registered_tools_.push_back(tool->name);
    if (model_context_.is_bound()) {
      model_context_->NotifyToolChange();
    }
    std::move(callback).Run();
  }

  void UnregisterScriptTool(const ScriptToolToken& tool_id) override {
    auto it = tool_names_by_id_.find(tool_id);
    if (it == tool_names_by_id_.end()) {
      return;
    }
    const String name = it->value;
    tool_names_by_id_.erase(it);
    registered_tools_.erase(
        std::remove(registered_tools_.begin(), registered_tools_.end(), name),
        registered_tools_.end());
    if (model_context_.is_bound()) {
      model_context_->NotifyToolChange();
    }
  }

  void GetScriptTools(
      const Vector<scoped_refptr<const SecurityOrigin>>& from_origins,
      GetScriptToolsCallback callback) override {
    Vector<mojom::blink::ExposedScriptToolPtr> tools;
    for (const auto& tool : exposed_tools_) {
      tools.push_back(tool.Clone());
    }
    std::move(callback).Run(std::move(tools));
  }

  void ExecuteRemoteScriptTool(
      const ToolInvocationToken& invocation_id,
      const ScriptToolToken& tool_id,
      const ::blink::FrameToken& tool_owner_frame_token,
      const ::scoped_refptr<const ::blink::SecurityOrigin>&
          expected_target_origin,
      mojom::blink::ScriptToolDataPtr input,
      ExecuteRemoteScriptToolCallback callback) override {
    if (remote_result_) {
      std::move(callback).Run(
          remote_result_->IsNull()
              ? nullptr
              : mojom::blink::ScriptToolData::NewJson(*remote_result_),
          std::nullopt, nullptr);
      return;
    }
    std::move(callback).Run(
        nullptr, mojom::blink::ExecuteRemoteScriptToolError::kNotFoundError,
        nullptr);
  }
  void CancelRemoteScriptTool(
      const ToolInvocationToken& invocation_id) override {}
  void RequestContinuationToken(
      const ToolInvocationToken& invocation_id,
      RequestContinuationTokenCallback callback) override {
    std::move(callback).Run(ContinuationToken(base::Uuid::GenerateRandomV4()));
  }
  void RedeemContinuationToken(
      const ContinuationToken& token,
      RedeemContinuationTokenCallback callback) override {
    std::move(callback).Run(false);
  }

  void SetScriptToolsReady(bool ready) override {
    script_tools_ready_updates_.push_back(ready);
  }
  void SetObservedFrameTokens(
      const Vector<FrameToken>& observed_frame_tokens) override {
    observed_frame_tokens_ = observed_frame_tokens;
    ++observed_frame_tokens_update_count_;
  }

  const Vector<String>& registered_tools() const { return registered_tools_; }

  // The tokens last received by `SetObservedFrameTokens()`, and how many times
  // it was called.
  const Vector<FrameToken>& observed_frame_tokens() const {
    return observed_frame_tokens_;
  }
  int observed_frame_tokens_update_count() const {
    return observed_frame_tokens_update_count_;
  }

  mojom::blink::ModelContext& model_context() { return *model_context_; }

  // Makes `GetScriptTools()` return `tools`.
  void set_exposed_tools(Vector<mojom::blink::ExposedScriptToolPtr> tools) {
    exposed_tools_ = std::move(tools);
  }

  // Makes `ExecuteRemoteScriptTool()` succeed with `result`, as if the tool's
  // document had sent it, instead of failing with `kNotFoundError`.
  void set_remote_result(const String& result) { remote_result_ = result; }

  // The values received by `SetScriptToolsReady()`, in order.
  const Vector<bool>& script_tools_ready_updates() const {
    return script_tools_ready_updates_;
  }

 private:
  mojo::AssociatedReceiver<mojom::blink::ModelContextHost> receiver_{this};
  mojo::AssociatedRemote<mojom::blink::ModelContext> model_context_;
  Vector<String> registered_tools_;
  Vector<FrameToken> observed_frame_tokens_;
  int observed_frame_tokens_update_count_ = 0;
  HashMap<ScriptToolToken, String> tool_names_by_id_;
  Vector<bool> script_tools_ready_updates_;
  Vector<mojom::blink::ExposedScriptToolPtr> exposed_tools_;
  std::optional<String> remote_result_;
};

class ModelContextTestBase : public SimTest {
 public:
  ModelContextTestBase() = default;
  explicit ModelContextTestBase(
      base::test::TaskEnvironment::TimeSource time_source)
      : SimTest(time_source) {}

  static void ForEachNaturalLanguageTool(
      const ModelContext& model_context,
      base::FunctionRef<void(const ToolData&)> func) {
    model_context.ForEachNaturalLanguageTool(func);
  }

  // Returns `model_context`'s tools, in `ForEachNaturalLanguageTool()` order.
  static HeapVector<Member<const ToolData>> ListTools(
      const ModelContext& model_context) {
    HeapVector<Member<const ToolData>> tools;
    ForEachNaturalLanguageTool(
        model_context, [&](const ToolData& tool) { tools.push_back(&tool); });
    return tools;
  }

  bool EvalJsBoolean(const char* script) {
    return MainFrame()
        .ExecuteScriptAndReturnValue(
            WebScriptSource(WebString::FromUtf8(script)))
        .As<v8::Boolean>()
        ->Value();
  }

  String EvalJsString(const char* script) {
    return ToCoreStringWithUndefinedOrNullCheck(
        Window().GetIsolate(),
        MainFrame().ExecuteScriptAndReturnValue(
            WebScriptSource(WebString::FromUtf8(script))));
  }

  int EvalJsInteger(const char* script) {
    return static_cast<int>(MainFrame()
                                .ExecuteScriptAndReturnValue(WebScriptSource(
                                    WebString::FromUtf8(script)))
                                .As<v8::Integer>()
                                ->Value());
  }

 protected:
  void SetUp() override {
    SimTest::SetUp();
    // In SimTest, web security is disabled and universal/file access from file
    // URLs is enabled by default. This forces documents to always use a
    // universal non-origin-keyed agent, bypassing the mock navigation agent
    // cluster key. We adjust these settings here to ensure the mock browser
    // navigation's agent cluster key is respected.
    GetDocument().GetSettings()->SetWebSecurityEnabled(true);
    GetDocument().GetSettings()->SetAllowUniversalAccessFromFileURLs(false);
    GetDocument().GetSettings()->SetAllowFileAccessFromFileURLs(false);
    GetDocument()
        .GetFrame()
        ->GetRemoteNavigationAssociatedInterfaces()
        ->OverrideBinderForTesting(
            mojom::blink::ModelContextHost::Name_,
            base::BindRepeating(&MockModelContextHost::Bind,
                                base::Unretained(&mock_model_context_host_)));
  }

  void TearDown() override {
    GetDocument()
        .GetFrame()
        ->GetRemoteNavigationAssociatedInterfaces()
        ->OverrideBinderForTesting(mojom::blink::ModelContextHost::Name_,
                                   base::NullCallback());
    SimTest::TearDown();
  }

  MockModelContextHost mock_model_context_host_;
};

class ModelContextTest : public ModelContextTestBase {
 public:
  ModelContextTest() = default;

 private:
  ScopedWebMCPForTest scoped_webmcp_{true};
  ScopedDeclarativeWebMCPForTest scoped_declarative_webmcp_{true};
};

TEST_F(ModelContextTest, ExecuteDeclarativeFormTool_InvalidInput) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"(
    <form toolautosubmit toolname="search_tool" tooldescription="Search the web" action="/search">
      <input type="text" name="query">
    </form>
  )");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;
  // Test with a field that doesn't exist in the form
  ExecuteToolById(
      model_context, ToolInvocationToken(),
      ToolIdFor(model_context, "search_tool"), "{\"nonexistent\": \"value\"}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            EXPECT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kInvalidInputArguments);
            EXPECT_EQ(res.error().message,
                      "Input contains a parameter \"nonexistent\" but there is "
                      "no such parameter for the tool");
            run_loop.Quit();
          }));
  run_loop.Run();
}

TEST_F(ModelContextTest, ExecuteDeclarativeFormTool_InvalidSelectValue) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"(
    <form toolautosubmit toolname="select_tool" tooldescription="Select an option">
      <select name="choice">
        <option value="a">A</option>
        <option value="b">B</option>
      </select>
    </form>
  )");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;
  ExecuteToolById(
      model_context, ToolInvocationToken(),
      ToolIdFor(model_context, "select_tool"), "{\"choice\": \"c\"}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            EXPECT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kInvalidInputArguments);
            EXPECT_EQ(res.error().message,
                      "Invalid value \"c\" for parameter choice");
            run_loop.Quit();
          }));
  run_loop.Run();
}

TEST_F(ModelContextTest, ExecuteDeclarativeFormTool_SPA_Reject) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));
  main_resource.Complete(R"(
    <form toolautosubmit toolname="search_tool" tooldescription="Search the web" action="/search">
      <input type=text name=query>
      <button type=submit>Submit</button>
    </form>
    <script>
      document.querySelector('form').addEventListener('submit', e => {
        window.submit_event_fired = true;
        e.preventDefault();
        e.respondWith(Promise.reject("rejection"));
      });
    </script>
  )");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;
  bool got_result = false;
  ExecuteToolById(
      model_context, ToolInvocationToken(),
      ToolIdFor(model_context, "search_tool"), "{\"query\": \"testing\"}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            got_result = true;
            ASSERT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kToolInvocationFailed);
            EXPECT_EQ(res.error().message, "respondWith promise was rejected");
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(got_result);
  EXPECT_TRUE(EvalJsBoolean("window.submit_event_fired"));
}

TEST_F(ModelContextTest, ExecuteDeclarativeFormTool_SPA_NoRespondWith) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));
  main_resource.Complete(R"(
    <form toolautosubmit toolname="search_tool" tooldescription="Search the web" action="/search">
      <input type=text name=query>
      <button type=submit>Submit</button>
    </form>
    <script>
      document.querySelector("form").addEventListener("submit", e => {
        window.submit_event_fired = true;
        e.preventDefault();
      });
    </script>
  )");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;
  bool got_result = false;
  ExecuteToolById(
      model_context, ToolInvocationToken(),
      ToolIdFor(model_context, "search_tool"), "{\"query\": \"testing\"}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            got_result = true;
            ASSERT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kToolInvocationFailed);
            EXPECT_EQ(res.error().message,
                      "The site has a programming error: it called "
                      "preventDefault() on the 'submit' event, without also "
                      "calling respondWith() with the tool result");
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_TRUE(got_result);
  EXPECT_TRUE(EvalJsBoolean("window.submit_event_fired"));
}

class MockFormValidationMessageClient
    : public GarbageCollected<MockFormValidationMessageClient>,
      public ValidationMessageClient {
 public:
  void ShowValidationMessage(Element& anchor,
                             const String&,
                             TextDirection,
                             const String&,
                             TextDirection) override {
    anchor_ = anchor;
  }

  void HideValidationMessage(const Element& anchor) override {
    if (anchor_ == &anchor) {
      anchor_ = nullptr;
    }
  }

  bool IsValidationMessageVisible(const Element& anchor) override {
    return anchor_ == &anchor;
  }

  void DocumentDetached(const Document&) override {}
  void DidChangeFocusTo(const Element*) override {}
  void WillBeDestroyed() override {}
  void Trace(Visitor* visitor) const override {
    visitor->Trace(anchor_);
    ValidationMessageClient::Trace(visitor);
  }

 private:
  Member<const Element> anchor_;
};

class ModelContextValidationTest : public ModelContextTest {
 public:
  void SetUp() override {
    ModelContextTest::SetUp();
    mock_client_ = MakeGarbageCollected<MockFormValidationMessageClient>();
    original_client_ =
        &Window().GetFrame()->GetPage()->GetValidationMessageClient();
    Window().GetFrame()->GetPage()->SetValidationMessageClientForTesting(
        mock_client_);
  }

  void TearDown() override {
    Window().GetFrame()->GetPage()->SetValidationMessageClientForTesting(
        original_client_);
    ModelContextTest::TearDown();
  }

 private:
  Persistent<MockFormValidationMessageClient> mock_client_;
  Persistent<ValidationMessageClient> original_client_;
};

TEST_F(ModelContextValidationTest,
       ExecuteDeclarativeFormTool_ValidationFailureDetails) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));
  main_resource.Complete(R"(
    <form toolautosubmit toolname="validation_tool" tooldescription="Validation">
      <input id=mytext type=text name=text_required required>
      <input id=mynumber type=number name=number_min min=10>
      <button type=submit>Submit</button>
    </form>
  )");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;
  bool got_result = false;
  ExecuteToolById(
      model_context, ToolInvocationToken(),
      ToolIdFor(model_context, "validation_tool"),
      "{\"text_required\": \"\", \"number_min\": 5}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            got_result = true;
            EXPECT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kToolInvocationFailed);
            EXPECT_EQ(
                res.error().message,
                "Form validation failed: text_required: "
                "<<ValidationValueMissing>>. number_min: range underflow. ");
            run_loop.Quit();
          }));
  run_loop.Run();
  EXPECT_TRUE(got_result);
}

TEST_F(ModelContextTest, ExecuteDeclarativeFormTool_Reset_Cancels) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));
  main_resource.Complete(R"(
    <body>
      <form toolname="search_tool" tooldescription="Search the web" action="/search">
        <input type=text name=query>
        <button type=submit>Submit</button>
      </form>
    </body>
  )");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;
  bool got_error = false;
  ExecuteToolById(
      model_context, ToolInvocationToken(),
      ToolIdFor(model_context, "search_tool"), "{\"query\": \"testing\"}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            got_error = true;
            ASSERT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kToolCancelled);
            EXPECT_EQ(res.error().message,
                      "Tool execution cancelled by a form reset");
            run_loop.Quit();
          }));

  // Run until the tool fills the form and focuses the button.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsBoolean(
        "document.activeElement === document.querySelector('button')");
  }));

  EXPECT_FALSE(got_error);
  EXPECT_TRUE(EvalJsBoolean(
      "document.querySelector('form').matches(':tool-form-active')"));

  // Reset the form
  MainFrame().ExecuteScript(
      WebScriptSource("document.querySelector('form').reset();"));

  run_loop.Run();

  EXPECT_TRUE(got_error);
  EXPECT_FALSE(EvalJsBoolean(
      "document.querySelector('form').matches(':tool-form-active')"));
}

TEST_F(ModelContextTest, ExecuteDeclarativeFormTool_UnrelatedSubmitAndRemove) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest search_resource("https://example.com/search", "text/html");
  LoadURL("https://example.com/");
  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));
  main_resource.Complete(R"HTML(
    <form toolname="search_tool" tooldescription="Search the web" action="/search">
      <input type=text name=query>
      <button type=submit>Submit</button>
    </form>
    <script>
      function doUnrelatedSubmit() {
        const form = document.querySelector('form');
        form.addEventListener('submit', e => {
          e.preventDefault();
          e.respondWith(Promise.resolve("dummy"));
        });
        form.requestSubmit();
        form.remove();
      }
    </script>
  )HTML");
  test::RunPendingTasks();
  auto* model_context = ModelContextSupplement::modelContext(GetDocument());
  base::RunLoop run_loop;
  bool got_callback = false;
  ExecuteToolById(
      model_context, ToolInvocationToken(),
      ToolIdFor(model_context, "search_tool"), "{\"query\": \"testing\"}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            got_callback = true;
            EXPECT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kToolCancelled);
            run_loop.Quit();
          }));

  // Run until the tool populates the form and is waiting for the user.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsBoolean(
        "document.querySelector('form').matches(':tool-form-active')");
  }));

  // Trigger the unrelated submit and remove.
  MainFrame().ExecuteScript(WebScriptSource(WebString("doUnrelatedSubmit()")));

  run_loop.Run();
  EXPECT_TRUE(got_callback);
}

TEST_F(ModelContextTest, ExecuteDeclarativeFormTool_PauseExecution) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(
    <form toolname="search_tool" tooldescription="Search the web" action="/search">
      <input type="text" name="query">
      <button type="submit">Submit</button>
    </form>
  )");
  test::RunPendingTasks();

  MockScriptToolHost mock_host;
  GetDocument()
      .GetExecutionContext()
      ->GetBrowserInterfaceBroker()
      .SetBinderForTesting(mojom::blink::ScriptToolHost::Name_,
                           base::BindRepeating(&MockScriptToolHost::Bind,
                                               base::Unretained(&mock_host)));

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;
  mock_host.set_run_loop(&run_loop);

  ExecuteToolById(model_context, ToolInvocationToken(),
                  ToolIdFor(model_context, "search_tool"),
                  "{\"query\": \"testing\"}",
                  base::BindLambdaForTesting(
                      [&](base::expected<String, ScriptToolError> res) {
                        ADD_FAILURE() << "Callback should not be called";
                      }));

  // Run until PauseExecution is called.
  run_loop.Run();

  EXPECT_TRUE(mock_host.pause_called());

  // Clean up the binder.
  GetDocument()
      .GetExecutionContext()
      ->GetBrowserInterfaceBroker()
      .SetBinderForTesting(mojom::blink::ScriptToolHost::Name_,
                           base::NullCallback());
}

// Input that doesn't parse to a JSON object never runs an imperative tool, so
// it doesn't fire `toolactivated` either. Only agents can send such input: page
// callers of `executeTool()` serialize an object.
TEST_F(ModelContextTest, ExecuteTool_UnparseableInput) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    window.inputs = [];
    window.activations = [];
    document.modelContext.addEventListener(
        "toolactivated", e => window.activations.push(e.toolName));
    document.modelContext.registerTool({
      name: "tool",
      description: "Records its input",
      execute: input => {
        window.inputs.push(input);
        return "executed";
      },
    });
    </script>
  )HTML");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());
  // Runs the tool with `input`, and returns its result.
  auto execute_tool = [&](const String& input) {
    base::test::TestFuture<base::expected<String, ScriptToolError>> result;
    const bool success = ExecuteToolById(model_context, ToolInvocationToken(),
                                         ToolIdFor(model_context, "tool"),
                                         input, result.GetCallback());
    EXPECT_EQ(success, result.Get().has_value());
    return result.Take();
  };

  // Truncated JSON, and JSON that isn't an object.
  for (const char* input : {R"({"text": "trunc)", "5", "null"}) {
    SCOPED_TRACE(input);
    auto result = execute_tool(input);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ScriptToolErrorCode::kInvalidInputArguments);
  }

  v8::HandleScope handle_scope(Window().GetIsolate());
  EXPECT_EQ(EvalJsInteger("window.inputs.length"), 0);
  EXPECT_EQ(EvalJsString("window.activations.join()"), "");

  // Valid input runs the tool, and activates it.
  auto result = execute_tool("{}");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), R"("executed")");
  EXPECT_EQ(EvalJsInteger("window.inputs.length"), 1);
  EXPECT_EQ(EvalJsString("window.activations.join()"), "tool");
}

// A tool without natural language properties takes structured input, which
// `Tool.execute()` only sends for objects. Structured input that isn't an
// object, which only a misbehaving caller renderer could send (it reaches the
// tool via the browser), fails like unparsable JSON, without running the tool.
// An object runs the tool, whose result is structured too.
TEST_F(ModelContextTest, ExecuteScriptTool_StructuredInput) {
  ScopedWebMCPv2ForTest scoped_webmcp_v2(true);
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    window.inputs = [];
    window.toolManager.registerTool({
      name: "tool",
      execute: input => {
        window.inputs.push(input);
        return new Map([["doubled", input.value * 2]]);
      },
    });
    </script>
  )HTML");
  test::RunPendingTasks();

  v8::Isolate* isolate = Window().GetIsolate();
  v8::HandleScope handle_scope(isolate);
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  const ScriptToolToken tool_id =
      mock_model_context_host_.RegisteredToolId("tool");

  // Executes the tool with the structured clone of what `script` evaluates to,
  // as `Tool.execute()` sends it, and returns the reply.
  auto execute_tool = [&](const char* script) {
    BlinkCloneableMessage message;
    message.message = SerializedScriptValue::Serialize(
        isolate,
        MainFrame().ExecuteScriptAndReturnValue(
            WebScriptSource(WebString::FromUtf8(script))),
        SerializedScriptValue::SerializeOptions(), ASSERT_NO_EXCEPTION);
    message.sender_origin = Window().GetSecurityOrigin()->IsolatedCopy();
    message.sender_agent_cluster_id = Window().GetAgentClusterID();
    base::test::TestFuture<mojom::blink::ScriptToolDataPtr,
                           std::optional<ScriptToolErrorCode>,
                           mojom::blink::ScriptToolRejectionPtr>
        future;
    mock_model_context_host_.model_context().ExecuteScriptTool(
        ToolInvocationToken(), tool_id,
        mojom::blink::ScriptToolData::NewStructured(std::move(message)),
        future.GetCallback());
    // Deliver the call, then run the reactions to the promise that the tool
    // returned.
    test::RunPendingTasks();
    GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();
    return future.Take();
  };

  for (const char* input : {"5", "null", "'a string'"}) {
    SCOPED_TRACE(input);
    auto [result, error, rejection] = execute_tool(input);
    EXPECT_FALSE(result);
    EXPECT_EQ(error, ScriptToolErrorCode::kInvalidInputArguments);
  }
  EXPECT_EQ(EvalJsInteger("window.inputs.length"), 0);

  auto [result, error, rejection] = execute_tool("({value: 21})");
  EXPECT_FALSE(error);
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_structured());
  v8::Local<v8::Value> value =
      result->get_structured().message->Deserialize(isolate);
  ASSERT_TRUE(value->IsMap());
  v8::Local<v8::Value> doubled;
  ASSERT_TRUE(
      value.As<v8::Map>()
          ->Get(script_state->GetContext(), V8AtomicString(isolate, "doubled"))
          .ToLocal(&doubled));
  ASSERT_TRUE(doubled->IsNumber());
  EXPECT_EQ(doubled.As<v8::Number>()->Value(), 42);
  EXPECT_EQ(EvalJsInteger("window.inputs.length"), 1);
}

// Structured input that the tool's realm refuses to deserialize fails the call
// without running the tool: input that only a same-origin caller may send
// (e.g., a FileSystemHandle) from another origin, input locked to another
// agent cluster, and malformed input, which only a misbehaving caller renderer
// sends. The cross-origin case is also
// covered end to end by
// external/wpt/webmcp/tool-source/tool-execute-structured.
TEST_F(ModelContextTest, ExecuteScriptTool_StructuredInputNotDeserializable) {
  ScopedWebMCPv2ForTest scoped_webmcp_v2(true);
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    window.inputs = [];
    window.toolManager.registerTool({
      name: "tool",
      execute: input => { window.inputs.push(input); },
    });
    </script>
  )HTML");
  test::RunPendingTasks();

  v8::Isolate* isolate = Window().GetIsolate();
  v8::HandleScope handle_scope(isolate);
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  const ScriptToolToken tool_id =
      mock_model_context_host_.RegisteredToolId("tool");

  auto execute_tool = [&](BlinkCloneableMessage message) {
    base::test::TestFuture<mojom::blink::ScriptToolDataPtr,
                           std::optional<ScriptToolErrorCode>,
                           mojom::blink::ScriptToolRejectionPtr>
        future;
    mock_model_context_host_.model_context().ExecuteScriptTool(
        ToolInvocationToken(), tool_id,
        mojom::blink::ScriptToolData::NewStructured(std::move(message)),
        future.GetCallback());
    test::RunPendingTasks();
    GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();
    return future.Take();
  };
  auto serialize_object = [&]() {
    return SerializedScriptValue::Serialize(
        isolate, v8::Object::New(isolate),
        SerializedScriptValue::SerializeOptions(), ASSERT_NO_EXCEPTION);
  };
  auto make_token = []() {
    mojo::PendingRemote<mojom::blink::FileSystemAccessTransferToken> token;
    token.InitWithNewPipeAndPassReceiver().reset();
    return token;
  };

  {
    // A value that requires an origin check (it carries a FileSystemHandle's
    // transfer token; the token itself is never redeemed) from another origin.
    BlinkCloneableMessage message;
    message.message = serialize_object();
    message.message->FileSystemAccessTokens().push_back(make_token());
    message.sender_origin =
        SecurityOrigin::CreateFromString("https://other.example");
    message.sender_agent_cluster_id = Window().GetAgentClusterID();
    auto [result, error, rejection] = execute_tool(std::move(message));
    EXPECT_FALSE(result);
    EXPECT_EQ(error, ScriptToolErrorCode::kInvalidInputArguments);
  }
  {
    // The same, without a sender origin at all.
    BlinkCloneableMessage message;
    message.message = serialize_object();
    message.message->FileSystemAccessTokens().push_back(make_token());
    message.sender_agent_cluster_id = Window().GetAgentClusterID();
    auto [result, error, rejection] = execute_tool(std::move(message));
    EXPECT_FALSE(result);
    EXPECT_EQ(error, ScriptToolErrorCode::kInvalidInputArguments);
  }
  {
    // Locked to a different agent cluster (for example, from a compromised
    // peer renderer, or once crbug.com/599870740 allows locked values).
    BlinkCloneableMessage message;
    message.message = serialize_object();
    message.sender_origin = Window().GetSecurityOrigin()->IsolatedCopy();
    message.sender_agent_cluster_id = base::UnguessableToken::Create();
    message.locked_to_sender_agent_cluster = true;
    auto [result, error, rejection] = execute_tool(std::move(message));
    EXPECT_FALSE(result);
    EXPECT_EQ(error, ScriptToolErrorCode::kInvalidInputArguments);
  }
  {
    // Truncated wire data, which `Deserialize()` reports as an error rather
    // than by throwing.
    scoped_refptr<SerializedScriptValue> whole = serialize_object();
    base::span<const uint8_t> wire = whole->GetWireData();
    BlinkCloneableMessage message;
    message.message =
        SerializedScriptValue::Create(wire.first(wire.size() / 2));
    message.sender_origin = Window().GetSecurityOrigin()->IsolatedCopy();
    message.sender_agent_cluster_id = Window().GetAgentClusterID();
    auto [result, error, rejection] = execute_tool(std::move(message));
    EXPECT_FALSE(result);
    EXPECT_EQ(error, ScriptToolErrorCode::kInvalidInputArguments);
  }
  EXPECT_EQ(EvalJsInteger("window.inputs.length"), 0);
}

// A tool rejecting with an agent-cluster-locked value omits `rejection->reason`
// rather than sending a `CloneableMessage` that can't cross the browser
// process (crbug.com/599870740).
TEST_F(ModelContextTest, ExecuteScriptTool_LockedRejectionReasonOmitted) {
  ScopedWebMCPv2ForTest scoped_webmcp_v2(true);
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    window.toolManager.registerTool({
      name: "tool",
      execute: () => Promise.reject({
        message: "boom",
        module: new WebAssembly.Module(
            new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00])),
      }),
    });
    </script>
  )HTML");
  test::RunPendingTasks();

  v8::Isolate* isolate = Window().GetIsolate();
  v8::HandleScope handle_scope(isolate);
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  const ScriptToolToken tool_id =
      mock_model_context_host_.RegisteredToolId("tool");

  BlinkCloneableMessage input;
  input.message = SerializedScriptValue::Serialize(
      isolate, v8::Object::New(isolate),
      SerializedScriptValue::SerializeOptions(), ASSERT_NO_EXCEPTION);
  input.sender_origin = Window().GetSecurityOrigin()->IsolatedCopy();
  input.sender_agent_cluster_id = Window().GetAgentClusterID();

  base::test::TestFuture<mojom::blink::ScriptToolDataPtr,
                         std::optional<ScriptToolErrorCode>,
                         mojom::blink::ScriptToolRejectionPtr>
      future;
  mock_model_context_host_.model_context().ExecuteScriptTool(
      ToolInvocationToken(), tool_id,
      mojom::blink::ScriptToolData::NewStructured(std::move(input)),
      future.GetCallback());
  test::RunPendingTasks();
  GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();

  auto [result, error, rejection] = future.Take();
  EXPECT_FALSE(result);
  EXPECT_EQ(error, ScriptToolErrorCode::kToolInvocationFailed);
  ASSERT_TRUE(rejection);
  EXPECT_EQ(rejection->message, "boom");
  EXPECT_FALSE(rejection->reason.has_value());
}

TEST_F(ModelContextTest, CancelTool) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(
    <body>
    <script>
    async function echo(obj) {
      return obj.text;
    }

    document.modelContext.registerTool({
      execute: echo,
      name: "echo",
      description: "echo input",
      inputSchema: {
          type: "object",
          properties: {
              "text": {
                  description: "Value to echo",
                  type: "string",
              }
          },
          required: ["text"]
      },
    });
  </script>
)");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  base::RunLoop run_loop;

  ToolInvocationToken invocation_id;
  bool success =
      ExecuteToolById(model_context, invocation_id,
                      ToolIdFor(model_context, "echo"), "{\"text\": \"hello\"}",
                      base::BindLambdaForTesting(
                          [&](base::expected<String, ScriptToolError> res) {
                            ASSERT_FALSE(res.has_value());
                            run_loop.Quit();
                          }));

  ASSERT_TRUE(success);
  model_context->CancelTool(invocation_id);
  run_loop.Run();
}

class ReentrantListener : public NativeEventListener {
 public:
  explicit ReentrantListener(ModelContext* model_context)
      : model_context_(model_context) {}
  void Invoke(ExecutionContext*, Event*) override {
    ++invoke_count_;
    // Trigger HashMap modification by adding a new execution.
    ExecuteToolById(model_context_, ToolInvocationToken(),
                    ToolIdFor(model_context_, "echo"), "{}", base::DoNothing());
  }
  void Trace(Visitor* visitor) const override {
    visitor->Trace(model_context_);
    NativeEventListener::Trace(visitor);
  }
  int invoke_count() const { return invoke_count_; }

 private:
  Member<ModelContext> model_context_;
  int invoke_count_ = 0;
};

TEST_F(ModelContextTest, CancelToolReentrancy) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));

  main_resource.Complete(R"(
    <body>
    <script>
    async function hang(obj) {
      return new Promise(() => {});
    }

    document.modelContext.registerTool({
      execute: hang,
      name: "hang",
      description: "never resolves",
    });

    // We also need another tool that can be executed.
    document.modelContext.registerTool({
      execute: async () => "done",
      name: "echo",
      description: "echo",
    });
  </script>
)");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  auto* listener = MakeGarbageCollected<ReentrantListener>(model_context);
  ModelContextSupplement::domModelContext(GetDocument())
      ->addEventListener(event_type_names::kToolcancel, listener, false);

  base::RunLoop run_loop;

  ToolInvocationToken invocation_id;
  bool success = ExecuteToolById(
      model_context, invocation_id, ToolIdFor(model_context, "hang"), "{}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            EXPECT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kToolCancelled);
            run_loop.Quit();
          }));

  ASSERT_TRUE(success);

  // This should trigger the toolcancel event, which re-enters and modifies
  // pending_executions_.
  model_context->CancelTool(invocation_id);

  run_loop.Run();
  EXPECT_EQ(listener->invoke_count(), 1);
}

TEST_F(ModelContextTest, CancelToolNonExistent) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"(<body></body>)");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());
  ToolInvocationToken invocation_id;
  // Cancel invocation that has not been executed.
  EXPECT_FALSE(model_context->CancelTool(invocation_id));
}

TEST_F(ModelContextTest, CancelToolAfterFinished) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(
    <body>
    <script>
    document.modelContext.registerTool({
      execute: async (obj) => "done",
      name: "echo",
      description: "echo",
    });
  </script>
)");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());
  base::RunLoop run_loop;

  ToolInvocationToken invocation_id;
  bool success = ExecuteToolById(
      model_context, invocation_id, ToolIdFor(model_context, "echo"), "{}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            EXPECT_TRUE(res.has_value());
            EXPECT_EQ(res.value(), R"("done")");
            run_loop.Quit();
          }));

  ASSERT_TRUE(success);
  run_loop.Run();  // Wait for tool to finish successfully.

  // Now that the tool has completed, it is no longer in pending_executions_.
  // CancelTool should return false.
  EXPECT_FALSE(model_context->CancelTool(invocation_id));
}

TEST_F(ModelContextTest, CancelToolUnregistered) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(
    <body>
    <script>
    async function hang(obj) {
      return new Promise(() => {});
    }

    const controller = new AbortController();
    document.modelContext.registerTool({
      execute: hang,
      name: "hang",
      description: "never resolves",
    }, {signal: controller.signal});
  </script>
)");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());
  base::RunLoop run_loop;

  ToolInvocationToken invocation_id;
  bool success = ExecuteToolById(
      model_context, invocation_id, ToolIdFor(model_context, "hang"), "{}",
      base::BindLambdaForTesting(
          [&](base::expected<String, ScriptToolError> res) {
            EXPECT_FALSE(res.has_value());
            EXPECT_EQ(res.error(), ScriptToolErrorCode::kToolCancelled);
            run_loop.Quit();
          }));

  ASSERT_TRUE(success);

  // Unregister the tool while execution is pending.
  MainFrame().ExecuteScript(WebScriptSource("controller.abort()"));
  ASSERT_TRUE(ListTools(*model_context).empty());

  // Attempting to cancel should still succeed and clean up the pending
  // execution.
  EXPECT_TRUE(model_context->CancelTool(invocation_id));
  run_loop.Run();
}

TEST_F(ModelContextTest, CancelToolDetachesDocument) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest iframe_resource("https://example.com/iframe.html", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(
    <body>
    <iframe id="test_iframe" src="iframe.html"></iframe>
    </body>
  )");

  iframe_resource.Complete(R"(
    <body>
    <script>
    async function hang(obj) {
      return new Promise(() => {});
    }

    document.modelContext.registerTool({
      execute: hang,
      name: "hang",
      description: "never resolves",
    });

    document.modelContext.addEventListener('toolcancel', () => {
      // Detach this document by removing the iframe from the parent document.
      parent.document.querySelector('#test_iframe').remove();
    });
    </script>
    </body>
  )");

  // Get the subframe's Document.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  Document* child_doc = child_frame->GetDocument();
  ASSERT_TRUE(child_doc);

  auto* child_model_context = ModelContextSupplement::modelContext(*child_doc);
  ASSERT_TRUE(child_model_context);

  ToolInvocationToken invocation_id;

  bool success = ExecuteToolById(child_model_context, invocation_id,
                                 ToolIdFor(child_model_context, "hang"), "{}",
                                 base::DoNothing());

  ASSERT_TRUE(success);

  // Trigger cancellation, which will synchronously detach the frame during
  // toolcancel event. This must not crash.
  child_model_context->CancelTool(invocation_id);

  // Verify the child frame is now detached.
  EXPECT_FALSE(GetDocument().GetFrame()->Tree().FirstChild());
}

class MockDeclarativeTool : public GarbageCollected<MockDeclarativeTool>,
                            public DeclarativeWebMCPTool {
 public:
  void ExecuteTool(
      const ToolInvocationToken& invocation_id,
      String input_arguments,
      base::OnceCallback<void(base::expected<String, ScriptToolError>)>
          done_callback) override {}

  void CancelTool() override {}

  String ToolName() const override { return "test_tool"; }
  const ScriptToolToken& ToolId() const override { return tool_id_; }
  String ToolDescription() const override { return "description"; }
  String ToolTitle() const override { return "title"; }
  String ComputeInputSchema() override { return "{}"; }
  Element* FormElement() const override { return nullptr; }
  void Trace(Visitor* visitor) const override {}

 private:
  const ScriptToolToken tool_id_;
};

TEST_F(ModelContextTest, ForEachNaturalLanguageToolGC) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete("<body></body>");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  ScriptToolToken tool_id;
  {
    auto* mock_tool = MakeGarbageCollected<MockDeclarativeTool>();
    tool_id = mock_tool->ToolId();
    ASSERT_TRUE(model_context->RegisterDeclarativeTool(mock_tool));
  }

  // Trigger GC, which should not reclaim mock_tool.
  ThreadState::Current()->CollectAllGarbageForTesting();

  // This should not crash and should find the tool.
  bool found = false;
  ForEachNaturalLanguageTool(*model_context, [&](const ToolData& tool) {
    if (tool.Name() == "test_tool") {
      found = true;
    }
  });
  EXPECT_TRUE(found);

  // Now unregister it.
  model_context->UnregisterTool(tool_id);

  // Trigger GC again. Now it should be reclaimed.
  ThreadState::Current()->CollectAllGarbageForTesting();

  found = false;
  ForEachNaturalLanguageTool(*model_context, [&](const ToolData& tool) {
    if (tool.Name() == "test_tool") {
      found = true;
    }
  });
  EXPECT_FALSE(found);
}

TEST_F(ModelContextTest, ForEachNaturalLanguageToolSkipsToolsWithoutThem) {
  ScopedWebMCPv2ForTest scoped_webmcp_v2(true);
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(<!DOCTYPE html>
    <script>
    window.toolManager.registerTool({
      execute: () => "true",
      name: "hidden",
    });
    window.toolManager.registerTool({
      execute: () => "true",
      name: "visible",
      naturalLanguageProperties: {
        description: "A visible tool",
        inputSchema: {type: "object"},
        outputSchema: {type: "object"},
      },
    });
    </script>
  )");

  test::RunPendingTasks();
  EXPECT_THAT(mock_model_context_host_.registered_tools(),
              testing::UnorderedElementsAre("hidden", "visible"));

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  Vector<String> names;
  ForEachNaturalLanguageTool(*model_context, [&](const ToolData& tool) {
    names.push_back(tool.Name());
  });
  EXPECT_THAT(names, testing::ElementsAre("visible"));
}

TEST_F(ModelContextTest, ListTools) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(<!DOCTYPE html>
    <script>
    document.modelContext.registerTool({
      execute: () => "true",
      name: "delete",
      description: "Delete everything",
    });
    document.modelContext.registerTool({
      execute: () => "true",
      name: "squash",
      description: "Squash history",
    });
    document.modelContext.registerTool({
      execute: () => "true",
      name: "append",
      description: "Append something",
    });
    </script>
  )");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  HeapVector<Member<const ToolData>> tools = ListTools(*model_context);
  ASSERT_EQ(3u, tools.size());

  EXPECT_EQ("append", tools[0]->Name());
  EXPECT_EQ("delete", tools[1]->Name());
  EXPECT_EQ("squash", tools[2]->Name());
}

// `waitForToolsUntil()` only tells the browser when the document's tools stop
// and start being ready, however many promises it was given.
TEST_F(ModelContextTest, WaitForToolsUntilNotifiesHostOnReadyTransitions) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(<!DOCTYPE html>
    <head>
    <script>
    const first = Promise.withResolvers();
    const second = Promise.withResolvers();
    document.modelContext.waitForToolsUntil(first.promise);
    document.modelContext.waitForToolsUntil(second.promise);
    </script>
    </head>
    <body></body>
  )");
  test::RunPendingTasks();
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false));

  // Still waiting on `second`.
  MainFrame().ExecuteScript(WebScriptSource("first.resolve()"));
  test::RunPendingTasks();
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false));

  // Rejection counts as settling.
  MainFrame().ExecuteScript(
      WebScriptSource("second.reject(new Error('nope'))"));
  test::RunPendingTasks();
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true));

  // An already-settled promise changes nothing.
  MainFrame().ExecuteScript(WebScriptSource(
      "document.modelContext.waitForToolsUntil(Promise.resolve());"
      "document.modelContext.waitForToolsUntil(Promise.reject(new Error()));"));
  test::RunPendingTasks();
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true));

  // A new pending promise starts a new not-ready period.
  MainFrame().ExecuteScript(
      WebScriptSource("const third = Promise.withResolvers();"
                      "document.modelContext.waitForToolsUntil(third.promise);"
                      "third.resolve();"));
  test::RunPendingTasks();
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true, false, true));
}

// Uses mock time, to run past when promises passed to `waitForToolsUntil()`
// expire.
class ModelContextWaitForToolsUntilExpiryTest : public ModelContextTestBase {
 public:
  ModelContextWaitForToolsUntilExpiryTest()
      : ModelContextTestBase(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  // Returns the line of the `waitForToolsUntil()` call for each warning that
  // its promise expired, in the order they were logged.
  Vector<unsigned> WarningLineNumbers() {
    Vector<unsigned> line_numbers;
    const ConsoleMessageStorage& storage =
        GetDocument().GetPage()->GetConsoleMessageStorage();
    for (wtf_size_t i = 0; i < storage.size(); ++i) {
      const ConsoleMessage* message = storage.at(i);
      if (message->Message().contains("waitForToolsUntil()")) {
        line_numbers.push_back(message->Location()->LineNumber());
      }
    }
    return line_numbers;
  }

 private:
  ScopedWebMCPForTest scoped_webmcp_{true};
};

// A promise that doesn't settle stops keeping tools not ready after 10 seconds,
// with a warning, and settling it after that changes nothing.
TEST_F(ModelContextWaitForToolsUntilExpiryTest, PendingPromiseExpires) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"(<!DOCTYPE html>
    <script>
    const first = Promise.withResolvers();
    document.modelContext.waitForToolsUntil(first.promise);
    </script>
  )");

  task_environment().FastForwardBy(base::Seconds(9));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false));
  EXPECT_THAT(WarningLineNumbers(), testing::IsEmpty());

  // The warning points at the `waitForToolsUntil()` call.
  task_environment().FastForwardBy(base::Seconds(1));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true));
  EXPECT_THAT(WarningLineNumbers(), testing::ElementsAre(4u));

  MainFrame().ExecuteScript(WebScriptSource("first.resolve()"));
  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true));
  EXPECT_THAT(WarningLineNumbers(), testing::ElementsAre(4u));
}

// Pending promises passed at different times each expire 10 seconds after
// they were passed.
TEST_F(ModelContextWaitForToolsUntilExpiryTest, PromisesExpireIndependently) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"(<!DOCTYPE html>
    <script>
    document.modelContext.waitForToolsUntil(new Promise(() => {}));
    </script>
  )");

  task_environment().FastForwardBy(base::Seconds(5));
  MainFrame().ExecuteScript(WebScriptSource(
      "document.modelContext.waitForToolsUntil(new Promise(() => {}));"));

  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false));
  EXPECT_THAT(WarningLineNumbers(), testing::ElementsAre(3u));

  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true));
  EXPECT_THAT(WarningLineNumbers(), testing::ElementsAre(3u, 1u));
}

// Each call that a promise is passed to expires on its own.
TEST_F(ModelContextWaitForToolsUntilExpiryTest, SamePromisePassedTwice) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"(<!DOCTYPE html>
    <script>
    const pending = new Promise(() => {});
    document.modelContext.waitForToolsUntil(pending);
    </script>
  )");

  task_environment().FastForwardBy(base::Seconds(5));
  MainFrame().ExecuteScript(
      WebScriptSource("document.modelContext.waitForToolsUntil(pending);"));

  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false));
  EXPECT_THAT(WarningLineNumbers(), testing::ElementsAre(4u));

  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true));
  EXPECT_THAT(WarningLineNumbers(), testing::ElementsAre(4u, 1u));
}

// Each promise expires on its own, and a promise that already settled neither
// counts again nor warns when it would have expired.
TEST_F(ModelContextWaitForToolsUntilExpiryTest, EachPromiseExpiresOnce) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"(<!DOCTYPE html>
    <script>
    const first = Promise.withResolvers();
    document.modelContext.waitForToolsUntil(first.promise);
    </script>
  )");

  task_environment().FastForwardBy(base::Seconds(5));
  MainFrame().ExecuteScript(WebScriptSource(
      "document.modelContext.waitForToolsUntil(new Promise(() => {}));"
      "first.resolve();"));

  // `first` would have expired now, but the second promise is still pending.
  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false));
  EXPECT_THAT(WarningLineNumbers(), testing::IsEmpty());

  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_THAT(mock_model_context_host_.script_tools_ready_updates(),
              testing::ElementsAre(false, true));
  EXPECT_THAT(WarningLineNumbers(), testing::ElementsAre(1u));
}

TEST_F(ModelContextTest, SourceLocation) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(<!DOCTYPE html>
    <script>
    document.modelContext.registerTool({
      execute: () => "true",
      name: "append",
      description: "Append something",
    });
    document.modelContext.registerTool({
      execute: () => "true",
      name: "delete",
      description: "Delete everything",
    });
    </script>
  )");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  HeapVector<Member<const ToolData>> tools = ListTools(*model_context);
  ASSERT_EQ(2u, tools.size());

  EXPECT_EQ("append", tools[0]->Name());
  ASSERT_TRUE(tools[0]->GetSourceLocation());
  EXPECT_EQ(3u, tools[0]->GetSourceLocation()->LineNumber());

  EXPECT_EQ("delete", tools[1]->Name());
  ASSERT_TRUE(tools[1]->GetSourceLocation());
  EXPECT_EQ(8u, tools[1]->GetSourceLocation()->LineNumber());
}

TEST_F(ModelContextTest, BackingFormElement) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(<!DOCTYPE html>
    <form
      id=book-table
      toolname=book-table
      tooldescription="Book a table">
    </form>
    <form
      id=leave-feedback
      toolname=leave-feedback
      tooldescription="leave-feedback">
    </form>
  )");
  test::RunPendingTasks();

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  HeapVector<Member<const ToolData>> tools = ListTools(*model_context);
  ASSERT_EQ(2u, tools.size());

  EXPECT_EQ("book-table", tools[0]->Name());
  ASSERT_TRUE(tools[0]->BackingFormElement());
  EXPECT_EQ("book-table", tools[0]->BackingFormElement()->GetIdAttribute());

  EXPECT_EQ("leave-feedback", tools[1]->Name());
  ASSERT_TRUE(tools[1]->BackingFormElement());
  EXPECT_EQ("leave-feedback", tools[1]->BackingFormElement()->GetIdAttribute());
}

class ModelContextMetricsTest : public SimTest {
 public:
  ModelContextMetricsTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  void SetUp() override {
    SimTest::SetUp();
    GetDocument().GetSettings()->SetWebSecurityEnabled(true);
    GetDocument().GetSettings()->SetAllowUniversalAccessFromFileURLs(false);
    GetDocument().GetSettings()->SetAllowFileAccessFromFileURLs(false);
  }

  void EvalJsString(std::string_view script) {
    MainFrame().ExecuteScript(WebScriptSource(WebString::FromUtf8(script)));
  }

 private:
  ScopedWebMCPForTest scoped_webmcp_{true};
  ScopedDeclarativeWebMCPForTest scoped_declarative_webmcp_{true};
};

TEST_F(ModelContextMetricsTest, RecordToolCountHistogram) {
  base::HistogramTester histogram_tester;

  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  main_resource.Complete(R"(<!DOCTYPE html>
    <form
      id=book-table
      toolname=book-table
      tooldescription="Book a table">
    </form>
    <form
      id=leave-feedback
      toolname=leave-feedback
      tooldescription="leave-feedback">
    </form>
  )");
  test::RunPendingTasks();

  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));

  task_environment().FastForwardBy(base::Seconds(2));
  EvalJsString(R"JS(document.modelContext.registerTool({
      execute: () => "true",
      name: "tool1",
      description: "Tool1",
    }))JS");

  task_environment().FastForwardBy(base::Seconds(2));
  for (int i = 2; i <= 4; i++) {
    // clang-format off
    EvalJsString(Format(R"JS(document.modelContext.registerTool({{
      execute: () => "true",
      name: "tool{}",
      description: "Tool{}",
    }}))JS", i, i).Utf8());
    // clang-format on
  }

  task_environment().FastForwardBy(base::Seconds(8));
  histogram_tester.ExpectUniqueSample("Blink.ModelContext.DelayedToolCount", 6,
                                      1);
}

TEST_F(ModelContextTest, fileURLAllowedWithoutOriginKeying) {
  SimRequest main_resource("file:///tmp/test.html", "text/html");
  LoadURL("file:///tmp/test.html");
  v8::HandleScope handle_scope(Window().GetIsolate());
  ScriptState::Scope script_scope(
      ToScriptStateForMainWorld(Window().GetFrame()));

  main_resource.Complete(R"HTML(
    <body>
    <script>
    window.registerToolError = null;
    window.registerToolMessage = null;
    try {
      document.modelContext.registerTool({
        name: "test_tool",
        description: "a test tool",
        execute: () => "success",
      });
    } catch (e) {
      window.registerToolError = e.name;
      window.registerToolMessage = e.message;
    }
    </script>
    </body>
  )HTML");
  test::RunPendingTasks();

  EXPECT_TRUE(EvalJsBoolean("window.registerToolError === null"));
  EXPECT_TRUE(EvalJsBoolean("window.registerToolMessage === null"));
}

TEST_F(ModelContextTest, fileURLAllowedForDeclarativeTool) {
  SimRequest main_resource("file:///tmp/test.html", "text/html");
  LoadURL("file:///tmp/test.html");
  main_resource.Complete("<body></body>");

  auto* model_context = ModelContextSupplement::modelContext(GetDocument());

  auto* mock_tool = MakeGarbageCollected<MockDeclarativeTool>();
  ASSERT_TRUE(model_context->RegisterDeclarativeTool(mock_tool));

  HeapVector<Member<const ToolData>> tools = ListTools(*model_context);
  ASSERT_EQ(1u, tools.size());
  EXPECT_EQ("test_tool", tools[0]->Name());
}

TEST_F(ModelContextTest, DeletedUnguessableTokenSentinelMatchesHashTraits) {
  EXPECT_TRUE(HashTraits<ScriptToolToken>::IsDeletedValue(
      ScriptToolToken(DeletedUnguessableTokenSentinel())));
  EXPECT_TRUE(HashTraits<ToolInvocationToken>::IsDeletedValue(
      ToolInvocationToken(DeletedUnguessableTokenSentinel())));
}

// Tests of tool schema validation that web platform tests cannot cover, since
// they depend on input that only agents can send, or on details that only
// agents, DevTools, and the console see. See the WPTs in
// external/wpt/webmcp/imperative/ for everything else.
class ModelContextSchemaValidationTest : public ModelContextTest {
 protected:
  // The APIs that a page can register a tool with.
  enum class RegistrationApi {
    // `window.toolManager.registerTool()`, with `naturalLanguageProperties`.
    kToolManager,
    // The legacy `document.modelContext.registerTool()`.
    kModelContext,
  };

  // Loads a page that registers a tool named "tool" with `input_schema`, a
  // JavaScript expression, using `api`. The page records the inputs that the
  // tool receives in `window.inputs`, and counts `toolactivated` events in
  // `window.activations`.
  void LoadPageWithTool(const char* input_schema,
                        RegistrationApi api = RegistrationApi::kToolManager) {
    const char* registration = api == RegistrationApi::kToolManager ? R"JS(
      window.toolManager.ontoolactivated = () => window.activations++;
      window.toolManager.registerTool({
        name: "tool",
        execute,
        naturalLanguageProperties: {
          description: "Records its input",
          inputSchema,
          outputSchema: {},
        },
      });)JS"
                                                                    : R"JS(
      document.modelContext.ontoolactivated = () => window.activations++;
      document.modelContext.registerTool({
        name: "tool",
        description: "Records its input",
        inputSchema,
        execute,
      });)JS";
    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(StrCat({R"HTML(<!DOCTYPE html>
      <script>
      window.inputs = [];
      window.activations = 0;
      const inputSchema = )HTML",
                                   input_schema, R"HTML(;
      const execute = input => {
        window.inputs.push(JSON.stringify(input));
        return "executed";
      };)HTML",
                                   registration, R"HTML(
      </script>
    )HTML"}));
    test::RunPendingTasks();
  }

  base::expected<String, ScriptToolError> ExecuteTool(
      const String& input_arguments) {
    auto* model_context = ModelContextSupplement::modelContext(GetDocument());
    std::optional<base::expected<String, ScriptToolError>> result;
    base::RunLoop run_loop;
    ExecuteToolById(model_context, ToolInvocationToken(),
                    ToolIdFor(model_context, "tool"), input_arguments,
                    base::BindLambdaForTesting(
                        [&](base::expected<String, ScriptToolError> res) {
                          result.emplace(std::move(res));
                          run_loop.Quit();
                        }));
    run_loop.Run();
    return std::move(*result);
  }

 private:
  ScopedWebMCPv2ForTest scoped_webmcp_v2_{true};
};

// `executeTool()` always serializes its input with `JSON.stringify()`, but
// agents can send any string. Input is validated exactly as `execute` would
// receive it.
TEST_F(ModelContextSchemaValidationTest, InputThatOnlyAgentsCanSend) {
  LoadPageWithTool(R"({
      type: "object",
      properties: {volume: {type: "number", maximum: 100}},
    })");
  v8::HandleScope handle_scope(Window().GetIsolate());

  // The last of duplicate properties wins, both for validation and `execute`.
  auto result = ExecuteTool(R"({"volume": 50, "volume": 150})");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ScriptToolErrorCode::kInvalidInputArguments);
  EXPECT_EQ(result.error().message,
            "Input arguments do not match the tool's inputSchema: /volume must "
            "be <= 100");
  result = ExecuteTool(R"({"volume": 150, "volume": 50})");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), R"("executed")");
  EXPECT_EQ(EvalJsString("window.inputs.join()"), R"({"volume":50})");

  // Numbers that overflow a double are rejected, even where the schema allows
  // any value.
  result = ExecuteTool(R"({"other": 1e400})");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ScriptToolErrorCode::kInvalidInputArguments);
  EXPECT_EQ(result.error().message,
            "Input arguments do not match the tool's inputSchema: (root) is "
            "nested too deeply, or contains a number that is too large");

  // "\v" is not a JSON escape sequence.
  result = ExecuteTool(R"({"other": "\v"})");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ScriptToolErrorCode::kInvalidInputArguments);
  EXPECT_EQ(result.error().message, "Failed to parse input arguments");

  // Only the valid input executed the tool, or activated it.
  EXPECT_EQ(EvalJsInteger("window.inputs.length"), 1);
  EXPECT_EQ(EvalJsInteger("window.activations"), 1);
}

// Agents, DevTools, and the page's console are told why input was rejected.
// Callers of `executeTool()` only see a "DataError".
TEST_F(ModelContextSchemaValidationTest, RejectedInputDetails) {
  LoadPageWithTool(R"({
      type: "object",
      properties: {
        "a/b": {type: "string"},
        "m~n": {type: "integer", minimum: 1},
      },
      required: ["id"],
    })");

  auto result = ExecuteTool(R"({"a/b": 1, "m~n": 0.5})");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ScriptToolErrorCode::kInvalidInputArguments);
  const char kDetails[] =
      "(root) must have required property 'id'; /a~1b must be string; /m~0n "
      "must be integer; /m~0n must be >= 1";
  EXPECT_EQ(result.error().message,
            StrCat({"Input arguments do not match the tool's inputSchema: ",
                    kDetails}));
  EXPECT_TRUE(ConsoleMessages().Contains(
      StrCat({"WebMCP: The tool \"tool\" was not executed, because its input "
              "does not match its inputSchema: ",
              kDetails})));
}

TEST_F(ModelContextSchemaValidationTest, ReportsAtMostTenErrors) {
  LoadPageWithTool(R"({type: "object", additionalProperties: false})");

  auto result = ExecuteTool(
      R"({"a": 0, "b": 0, "c": 0, "d": 0, "e": 0, "f": 0, "g": 0, "h": 0,
          "i": 0, "j": 0, "k": 0, "l": 0})");
  ASSERT_FALSE(result.has_value());
  const String& message = result.error().message;
  constexpr char kError[] = "must NOT have additional property";
  wtf_size_t error_count = 0;
  for (wtf_size_t position = message.find(kError); position != String::npos;
       position = message.find(kError, position + 1)) {
    ++error_count;
  }
  EXPECT_EQ(error_count, 10u);
  EXPECT_TRUE(message.contains("property 'j'"));
  EXPECT_FALSE(message.contains("property 'k'"));
}

// Error details quote property names, which agents choose, so they truncate
// long ones, both in messages and in JSON Pointers.
TEST_F(ModelContextSchemaValidationTest, RejectedInputDetailsTruncateNames) {
  LoadPageWithTool(R"({
      type: "object",
      additionalProperties: {type: "object", additionalProperties: false},
    })");
  v8::HandleScope handle_scope(Window().GetIsolate());

  const String x_name = String::FromUtf8(std::string(200, 'x'));
  const String y_name = String::FromUtf8(std::string(200, 'y'));
  auto result =
      ExecuteTool(StrCat({R"({")", x_name, R"(": {")", y_name, R"(": 1}})"}));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().message,
            StrCat({"Input arguments do not match the tool's inputSchema: /",
                    String::FromUtf8(std::string(128, 'x')),
                    "... must NOT have additional property '",
                    String::FromUtf8(std::string(128, 'y')), "...'"}));

  // Truncation doesn't split a surrogate pair: a name whose 128th and 129th
  // code units form one is cut before it.
  const String emoji_name =
      StrCat({String::FromUtf8(std::string(127, 'x')), u"\U0001F600",
              String::FromUtf8(std::string(100, 'x'))});
  result = ExecuteTool(StrCat({R"({")", emoji_name, R"(": {"y": 1}})"}));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().message,
            StrCat({"Input arguments do not match the tool's inputSchema: /",
                    String::FromUtf8(std::string(127, 'x')),
                    "... must NOT have additional property 'y'"}));
}

TEST_F(ModelContextSchemaValidationTest, RegistrationErrorMessages) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    window.errors = [];
    function register(name, inputSchema, outputSchema) {
      window.toolManager.registerTool({
        name,
        execute: () => {},
        naturalLanguageProperties: {
          description: "Has an invalid schema",
          inputSchema,
          outputSchema,
        },
      }).catch(e => window.errors.push(`${e.name}: ${e.message}`));
    }
    register("a", {
      type: "object",
      properties: {"x/y": {type: "object", someOf: []}},
    }, {});
    register("b", {type: "string"}, {});
    register("c", {type: "object", items: {minItems: -1}}, {});
    </script>
  )HTML");
  test::RunPendingTasks();

  v8::HandleScope handle_scope(Window().GetIsolate());
  EXPECT_EQ(
      EvalJsString("window.errors.join('\\n')"),
      "NotSupportedError: Invalid inputSchema at /properties/x~1y/someOf: "
      "\"someOf\" is not a supported keyword.\n"
      "TypeError: Invalid inputSchema: The root schema must have "
      "\"type\": \"object\", since tool arguments are always objects.\n"
      "TypeError: Invalid inputSchema at /items/minItems: \"minItems\" "
      "must be a non-negative integer.");
}

// Only tools registered with `naturalLanguageProperties` are validated, so
// tools registered with the legacy `document.modelContext.registerTool()` are
// not, at registration or at execution.
TEST_F(ModelContextSchemaValidationTest, LegacyToolsAreNotValidated) {
  LoadPageWithTool(R"({
      type: "object",
      someOf: [],
      properties: {n: {type: "integer"}},
    })",
                   RegistrationApi::kModelContext);
  v8::HandleScope handle_scope(Window().GetIsolate());

  auto result = ExecuteTool(R"({"n": "not an integer"})");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), R"("executed")");
  EXPECT_EQ(EvalJsString("window.inputs.join()"), R"({"n":"not an integer"})");
}

// A schema that nests too deeply to parse into a `JSONValue` is rejected
// before it is compiled.
TEST_F(ModelContextSchemaValidationTest, SchemaNestingLimit) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    let nested = {};
    for (let i = 0; i < 300; ++i) {
      nested = {a: nested};
    }
    window.toolManager.registerTool({
      name: "tool",
      execute: () => {},
      naturalLanguageProperties: {
        description: "Has an inputSchema that nests too deeply",
        inputSchema: {type: "object", const: nested},
        outputSchema: {},
      },
    }).then(() => window.result = "registered",
            e => window.result = `${e.name}: ${e.message}`);
    </script>
  )HTML");
  test::RunPendingTasks();

  v8::HandleScope handle_scope(Window().GetIsolate());
  EXPECT_EQ(EvalJsString("window.result"),
            "TypeError: Failed to execute 'registerTool' on 'ToolManager': "
            "invalid input schema: is nested too deeply");
}

// Only tools registered with `naturalLanguageProperties` must have
// `"type": "object"` at the root of their `inputSchema` (see
// tool-manager-register-tool.tentative.https.html), so tools registered with
// the legacy `document.modelContext.registerTool()` can still omit it.
TEST_F(ModelContextTest, LegacyInputSchemaWithoutObjectType) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    document.modelContext.registerTool({
      name: "legacy_tool",
      description: "A tool whose inputSchema does not describe an object",
      inputSchema: {description: "Anything"},
      execute: () => "done",
    });
    </script>
  )HTML");
  test::RunPendingTasks();

  // Legacy tools have natural language properties, so they're exposed to
  // embedders.
  auto* model_context = ModelContextSupplement::modelContext(GetDocument());
  HeapVector<Member<const ToolData>> tools = ListTools(*model_context);
  ASSERT_EQ(1u, tools.size());
  EXPECT_EQ("legacy_tool", tools[0]->Name());
}

// Test that the frames that ToolSources observe are sent to the browser with
// `ModelContextHost::SetObservedFrameTokens()`, and that the tools the browser
// sends back with `ModelContext::NotifyObservedScriptToolsChanged()` reach the
// ToolSources.
TEST_F(ModelContextTest, ObservedFrameTokensRoundTrip) {
  ScopedWebMCPv2ForTest scoped_webmcp_v2(true);
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(<!DOCTYPE html>
    <script>
    window.updates = [];
    window.controller = new AbortController();
    window.source = new ToolSource(window, {signal: controller.signal});
    source.onchange = () => updates.push(source.tools.map(t => t.name).join());
    </script>
  )HTML");
  test::RunPendingTasks();

  const FrameToken main_token = GetDocument().GetFrame()->GetFrameToken();
  ASSERT_EQ(mock_model_context_host_.observed_frame_tokens_update_count(), 1);
  EXPECT_THAT(mock_model_context_host_.observed_frame_tokens(),
              testing::ElementsAre(main_token));

  auto tool = mojom::blink::ScriptTool::New();
  tool->tool_id = ScriptToolToken();
  tool->name = "tool";
  tool->natural_language_properties =
      mojom::blink::NaturalLanguageProperties::New();
  tool->natural_language_properties->description = "A tool";
  Vector<mojom::blink::ExposedScriptToolPtr> tools;
  tools.push_back(mojom::blink::ExposedScriptTool::New(
      std::move(tool), main_token,
      SecurityOrigin::CreateFromString("https://example.com")));
  mock_model_context_host_.model_context().NotifyObservedScriptToolsChanged(
      main_token, std::move(tools));
  test::RunPendingTasks();
  v8::HandleScope handle_scope(Window().GetIsolate());
  EXPECT_EQ(EvalJsString("window.updates.join(';')"), "tool");

  // Stopping the ToolSource stops observing the frame.
  MainFrame().ExecuteScript(WebScriptSource("controller.abort()"));
  test::RunPendingTasks();
  EXPECT_EQ(mock_model_context_host_.observed_frame_tokens_update_count(), 2);
  EXPECT_TRUE(mock_model_context_host_.observed_frame_tokens().empty());
}

// Registers tools that resolve with a variety of values.
constexpr char kResultToolsPage[] = R"HTML(<!DOCTYPE html>
  <script>
  for (const [name, result] of Object.entries({
    string: "hello",
    empty_string: "",
    number: 42,
    object: {a: [1, "two"]},
    no_result: undefined,
    not_a_number: NaN,
    symbol: Symbol("result"),
    bigint: 10n,
    function: () => {},
  })) {
    document.modelContext.registerTool({
      name,
      description: name,
      execute: async () => result,
    });
  }
  </script>
)HTML";

constexpr char kExecuteTool[] = "document.modelContext.executeTool(tool, {})";
constexpr char kToolExecute[] = "tool.execute({})";

class ModelContextToolResultTest : public ModelContextTest {
 protected:
  void LoadPage(const String& html) {
    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(html);
    test::RunPendingTasks();
  }

  // Executes the tool named `name` as an agent would, and returns the result
  // string that the tool's document produces, or "error" if the call fails.
  String ExecuteToolAndGetResult(const String& name) {
    auto* model_context = ModelContextSupplement::modelContext(GetDocument());
    base::test::TestFuture<base::expected<String, ScriptToolError>> future;
    ExecuteToolById(model_context, ToolInvocationToken(),
                    ToolIdFor(model_context, name), "{}", future.GetCallback());
    // Run the reactions to the promise that the tool returned.
    GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();
    base::expected<String, ScriptToolError> result = future.Take();
    if (!result.has_value()) {
      EXPECT_EQ(result.error(), ScriptToolErrorCode::kToolInvocationFailed);
      return "error";
    }
    return result.value();
  }

  // Calls `execute_tool` from script, which executes `tool`, a tool whose
  // execution the mock browser completes with `result`, as if the tool's
  // document had sent it. Returns the type and JSON serialization of the value
  // that `execute_tool` resolves with, or the name of the error it rejects
  // with.
  String ExecuteToolFromScript(const String& result,
                               const char* execute_tool = kExecuteTool) {
    auto exposed_tool = mojom::blink::ExposedScriptTool::New();
    exposed_tool->tool = mojom::blink::ScriptTool::New();
    exposed_tool->tool->tool_id = ScriptToolToken();
    exposed_tool->tool->name = "remote_tool";
    // The mock browser completes the execution with a JSON result, which only
    // tools with natural language properties send.
    exposed_tool->tool->natural_language_properties =
        mojom::blink::NaturalLanguageProperties::New();
    exposed_tool->tool->natural_language_properties->description =
        "Remote tool";
    exposed_tool->tool_owner_frame_token =
        GetDocument().GetFrame()->GetFrameToken();
    exposed_tool->origin =
        SecurityOrigin::CreateFromString("https://example.com");
    Vector<mojom::blink::ExposedScriptToolPtr> tools;
    tools.push_back(std::move(exposed_tool));
    mock_model_context_host_.set_exposed_tools(std::move(tools));
    mock_model_context_host_.set_remote_result(result);

    const String execute_tool_arrow =
        StrCat({"(([tool]) => ", execute_tool, ")"});
    MainFrame().ExecuteScript(WebScriptSource(StrCat({R"JS(
      window.settled = undefined;
      document.modelContext.getTools()
          .then()JS",
                                                      execute_tool_arrow,
                                                      R"JS()
          .then(value => {
                  window.settled = `${typeof value}:${JSON.stringify(value)}`;
                },
                error => { window.settled = `rejected:${error.name}`; });
    )JS"})));
    EXPECT_TRUE(base::test::RunUntil([&] {
      v8::HandleScope handle_scope(Window().GetIsolate());
      return EvalJsBoolean("window.settled !== undefined");
    }));
    v8::HandleScope handle_scope(Window().GetIsolate());
    return EvalJsString("window.settled");
  }
};

// A tool's document reports its result as JSON (see
// `SerializeToolResultToJSON()`). This is the wire format, which the agent and
// DevTools receive as is, while `executeTool()` decodes string results: see
// wpt_internal/webmcp/executeTool-result.https.html.
TEST_F(ModelContextToolResultTest, JSONResult) {
  ScopedWebMCPv2ForTest scoped_webmcp_v2(true);
  LoadPage(kResultToolsPage);

  EXPECT_EQ(ExecuteToolAndGetResult("string"), R"("hello")");
  EXPECT_EQ(ExecuteToolAndGetResult("empty_string"), R"("")");
  EXPECT_EQ(ExecuteToolAndGetResult("number"), "42");
  EXPECT_EQ(ExecuteToolAndGetResult("object"), R"({"a":[1,"two"]})");
  // JSON can't represent `undefined`, so a tool that returns nothing reports
  // `null`. `JSON.stringify()` turns NaN into `null` too.
  EXPECT_EQ(ExecuteToolAndGetResult("no_result"), "null");
  EXPECT_EQ(ExecuteToolAndGetResult("not_a_number"), "null");
  // Other values that JSON can't represent fail the call.
  EXPECT_EQ(ExecuteToolAndGetResult("symbol"), "error");
  EXPECT_EQ(ExecuteToolAndGetResult("bigint"), "error");
  EXPECT_EQ(ExecuteToolAndGetResult("function"), "error");
}

// The results that `executeTool()` can get from the browser but that no web
// test can produce. The web-observable cases are covered by
// wpt_internal/webmcp/executeTool-result.https.html.
TEST_F(ModelContextToolResultTest, ExecuteToolResolvesWithString) {
  LoadPage("<!DOCTYPE html>");

  // A null result means that a declarative tool's form submission navigated.
  EXPECT_EQ(ExecuteToolFromScript(String()), "object:null");
  // Only a compromised renderer sends a result that isn't JSON, which resolves
  // `executeTool()` as is.
  EXPECT_EQ(ExecuteToolFromScript(R"("unterminated)"),
            R"(string:"\"unterminated")");
}

// The results that `Tool.execute()` can get from the browser but that no web
// test can produce. The web-observable cases are covered by
// external/wpt/webmcp/tool-source/tool-execute-json-result.https.html.
TEST_F(ModelContextToolResultTest, ToolExecuteResolvesWithJSONValue) {
  ScopedWebMCPv2ForTest scoped_webmcp_v2(true);
  LoadPage("<!DOCTYPE html>");

  // A null result means that a declarative tool's form submission navigated.
  EXPECT_EQ(ExecuteToolFromScript(String(), kToolExecute), "object:null");
  // Only a compromised renderer sends a result that isn't JSON.
  EXPECT_EQ(ExecuteToolFromScript("hello", kToolExecute),
            "rejected:OperationError");
}

}  // namespace blink
