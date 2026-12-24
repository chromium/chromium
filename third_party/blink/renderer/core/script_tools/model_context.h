// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_MODEL_CONTEXT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_MODEL_CONTEXT_H_

#include <concepts>
#include <optional>
#include <variant>

#include "base/functional/callback.h"
#include "base/types/pass_key.h"
#include "base/unguessable_token.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/model_context.mojom-blink.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-blink-forward.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/scoped_abort_state.h"
#include "third_party/blink/renderer/core/script_tools/script_tool_types.h"
#include "third_party/blink/renderer/platform/allow_discouraged_type.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_receiver.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_remote.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_remote.h"
#include "third_party/blink/renderer/platform/wtf/base_hash_traits.h"

namespace blink {
class AbortController;
class DOMException;
class Document;
class Element;
class ExceptionState;
class InspectorWebMCPAgent;
class SourceLocation;
class ModelContext;
class ModelContextGetToolOptions;
class ModelContextTool;
class ModelContextToolInvocation;
class Tool;
class ToolManagerTool;
class ToolSchema;
class V8ToolExecuteCallback;

class DeclarativeWebMCPTool : public GarbageCollectedMixin {
 public:
  // Executes the associated tool and invokes `done_callback` with the result
  // when the execution is finished. The callback is invoked with a null string
  // if the execution resulted in a navigation, or an error if the execution
  // failed.
  virtual void ExecuteTool(
      const ToolInvocationToken& invocation_id,
      String input_arguments,
      base::OnceCallback<void(base::expected<String, ScriptToolError>)>
          done_callback) = 0;

  virtual void CancelTool() = 0;

  virtual String ToolName() const = 0;

  // The unique, non-web-exposed identifier of this tool. It is fixed for the
  // lifetime of the object, and is used to register and unregister the tool.
  virtual const ScriptToolToken& ToolId() const = 0;

  virtual String ToolDescription() const = 0;

  virtual String ToolTitle() const = 0;

  // Returns the input json-schema associated with the tool.
  virtual String ComputeInputSchema() = 0;

  // The <form> backing this declarative tool.
  virtual Element* FormElement() const = 0;
};

class CORE_EXPORT ToolData : public GarbageCollected<ToolData> {
 public:
  // Creates a JS-backed tool. `input_schema_for_validation` is null if the
  // tool's input isn't validated.
  ToolData(base::PassKey<ModelContext>,
           mojo::StructPtr<mojom::blink::ScriptTool> script_tool,
           V8ToolExecuteCallback* v8_tool_function,
           SourceLocation* source_location,
           AbortSignal::AlgorithmHandle* abort_handle,
           const ToolSchema* input_schema_for_validation)
      : script_tool_(std::move(script_tool)),
        v8_tool_function_(v8_tool_function),
        source_location_(source_location),
        abort_algorithm_handle_(abort_handle),
        input_schema_for_validation_(input_schema_for_validation) {}

  // Creates a declarative (<form>-backed) tool.
  ToolData(base::PassKey<ModelContext>,
           mojo::StructPtr<mojom::blink::ScriptTool> script_tool,
           DeclarativeWebMCPTool* declarative_tool)
      : script_tool_(std::move(script_tool)),
        declarative_tool_(declarative_tool) {}

  const String& Name() const;

  // The stable, non-web-exposed identifier minted for this tool at
  // registration time. This is the key that both `ModelContext::tool_map_` and
  // the browser process use to look the tool up.
  const ScriptToolToken& Id() const { return script_tool_->tool_id.value(); }

  const mojom::blink::ScriptTool& ScriptTool() const { return *script_tool_; }

  // Whether this tool has natural language properties.
  bool HasNaturalLanguageProperties() const {
    return !!script_tool_->natural_language_properties;
  }

  // If this is a JS-provided tool, returns the source location
  // of the call to registerTool(). Otherwise, returns nullptr.
  SourceLocation* GetSourceLocation() const;

  // If this is a declarative tool, returns the <form> element
  // that provided this tool. Otherwise, returns nullptr.
  Element* BackingFormElement() const;

  void Trace(Visitor* visitor) const;

 private:
  friend class ModelContext;

  V8ToolExecuteCallback* GetV8ToolExecuteCallback() const {
    return v8_tool_function_;
  }
  DeclarativeWebMCPTool* DeclarativeTool() const { return declarative_tool_; }
  const ToolSchema* InputSchemaForValidation() const {
    return input_schema_for_validation_;
  }

  bool RefreshDeclarativeInputSchema();

  mojo::StructPtr<mojom::blink::ScriptTool> script_tool_;
  // A JS-provided MCP tool:
  Member<V8ToolExecuteCallback> v8_tool_function_;
  // Used for declarative (form-based) MCP tools only:
  Member<DeclarativeWebMCPTool> declarative_tool_;
  // For JS-provided MCP tools, the location of the registerTool() call.
  Member<SourceLocation> source_location_;
  // Keeps the abort algorithm handle alive as long as the tool is registered.
  Member<AbortSignal::AlgorithmHandle> abort_algorithm_handle_ = nullptr;
  // The compiled form of `script_tool_`'s `input_schema`, which tool input is
  // validated against. Never exposed to script or sent to the browser; they
  // only see `script_tool_`'s `input_schema` string.
  Member<const ToolSchema> input_schema_for_validation_;
};

// The IDL types that a remote tool execution's promise resolves with:
// `document.modelContext.executeTool()` resolves with the tool's result as a
// string, and `Tool.execute()` resolves with it as a JSON value.
template <typename T>
concept ToolExecutionResultIDLType =
    std::same_as<T, IDLNullable<IDLString>> || std::same_as<T, IDLAny>;

class CORE_EXPORT ModelContext : public GarbageCollected<ModelContext>,
                                 public mojom::blink::ModelContext {
 public:
  ModelContext(Document& document);

  // Returns true if declarative (<form>-based) WebMCP is enabled in `context`.
  // Declarative WebMCP is gated by its own runtime feature (which is also
  // enabled by the WebMCP origin trial), but it builds on top of the
  // imperative WebMCP infrastructure, so this also requires `WebMCP` to be
  // enabled (via flag or origin trial). This ensures the kWebMCP kill switch
  // disables both.
  static bool IsDeclarativeWebMCPEnabled(const ExecutionContext* context);

  // Queries for the list of tools must go through the browser process. This
  // temporarily gives the WebMCP CDP domain access to the renderer's list of
  // tools. No new callers are permitted.
  // TODO(crbug.com/599962082): Remove this once the CDP/WebDriver API surface
  // is clear and it can be switched over to querying in the browser.
  void ForEachNaturalLanguageTool(
      base::PassKey<InspectorWebMCPAgent>,
      base::FunctionRef<void(const ToolData&)> func) const {
    ForEachNaturalLanguageTool(func);
  }

  // Used by the `window.toolManager` web API.
  ScriptPromise<IDLUndefined> RegisterTool(
      ScriptState* script_state,
      ToolManagerTool* tool,
      const Vector<String>& exposed_to,
      const Vector<String>& composition_under_ancestors,
      AbortSignal* signal);
  // Used by the `document.modelContext` web API.
  ScriptPromise<IDLUndefined> LegacyRegisterTool(
      ScriptState* script_state,
      ModelContextTool* tool,
      const Vector<String>& exposed_to,
      AbortSignal* signal);
  // Used by the `document.modelContext` web API.
  ScriptPromise<IDLSequence<Tool>> LegacyGetTools(
      ScriptState* script_state,
      const ModelContextGetToolOptions* options = nullptr);
  // Used by the `document.modelContext.executeTool()` and `Tool.execute()` web
  // APIs. Executes `tool` on behalf of this document. `input_object` is empty
  // when the argument was omitted or explicitly `undefined`, in which case we
  // manually treat it as an empty object, by constructing a new one in its
  // place. `signal` is null if no signal was passed. `IDLResolvedType` selects
  // how the promise resolves, per `ToolExecutionResultIDLType`.
  template <ToolExecutionResultIDLType IDLResolvedType>
  ScriptPromise<IDLResolvedType> ExecuteRemoteTool(ScriptState* script_state,
                                                   Tool* tool,
                                                   ScriptObject input_object,
                                                   AbortSignal* signal);
  ScriptPromise<IDLUndefined> ResumeTool(ScriptState* script_state,
                                         const String& token,
                                         V8ToolExecuteCallback* callback);
  ScriptPromise<IDLString> RequestContinuationToken(
      base::PassKey<ModelContextToolInvocation>,
      ScriptState* script_state,
      const ToolInvocationToken& invocation_id,
      bool& did_request_token);

  // Marks this document's tools as not ready until `promise` settles.
  void WaitForToolsUntil(ScriptState* script_state,
                         ScriptPromise<IDLAny> promise,
                         ExceptionState& exception_state);

  // Returns the id of the tool with natural language properties that `tool`
  // selects, or null if there is none.
  //
  // TODO(https://crbug.com/536063275): Stop selecting tools by name, once all
  // embedders always identify tools by ID. Two embedders still execute tools
  // by name:
  //   - DevTools: `WebMCP.invokeTool` accepts a `toolName`, and must keep doing
  //     so through a deprecation window so that existing CDP clients can
  //     migrate to `toolId`.
  //   - Actor: it executes by ID when a prior observation pinned one, but falls
  //     back to the name when the model acts without one.
  std::optional<ScriptToolToken> FindNaturalLanguageTool(
      const mojom::blink::ScriptToolSelector& tool) const;

  bool ExecuteNaturalLanguageTool(ToolInvocationToken invocation_id,
                                  const ScriptToolToken& tool_id,
                                  const String& input_arguments,
                                  NaturalLanguageToolExecutedCallback callback);
  // Like `ExecuteNaturalLanguageTool()`, but for embedders that identify tools
  // by name. If no tool with natural language properties is currently
  // registered under `name`, this reports the failure in terms of `name`.
  bool ExecuteNaturalLanguageToolByName(
      ToolInvocationToken invocation_id,
      const String& name,
      const String& input_arguments,
      NaturalLanguageToolExecutedCallback callback);
  using CrossDocumentScriptToolResultCallback =
      base::OnceCallback<void(String)>;
  void GetCrossDocumentScriptToolResult(
      const ToolInvocationToken& invocation_id,
      CrossDocumentScriptToolResultCallback result_callback);

  bool CancelTool(ToolInvocationToken invocation_id);

  // Returns whether `tool` was registered. Registration is rejected if, e.g.,
  // `tool`'s name is invalid or already taken. The caller must not unregister a
  // rejected tool.
  [[nodiscard]] bool RegisterDeclarativeTool(DeclarativeWebMCPTool* tool);
  // Unregisters the tool identified by `tool_id`, which must be registered.
  // Used for both imperative tools (when their `AbortSignal` aborts) and
  // declarative tools (when their form stops being a tool).
  void UnregisterTool(const ScriptToolToken& tool_id);
  void PauseExecution();

  // Replaces the frame tokens whose tools this document observes. See
  // `mojom::blink::ModelContextHost::SetObservedFrameTokens()`.
  void SetObservedFrameTokens(Vector<FrameToken> observed_frame_tokens);

  void DidFinishParsing();

  void Trace(Visitor*) const;

 private:
  friend class ModelContextTestBase;

  class ToolFunctionFinishedCallback;
  class ToolUnregisterAbortAlgorithm;
  class PendingWaitForToolsPromise;

  ExecutionContext* GetExecutionContext() const;

  // Calls `func` for each registered tool with natural language properties, in
  // `CodeUnitCompareLessThan()` order of their names.
  void ForEachNaturalLanguageTool(
      base::FunctionRef<void(const ToolData&)> func) const;

  // Shared by `RegisterTool()` and `LegacyRegisterTool()`:
  //
  // Returns the exception that registering a tool named `name` must reject
  // with, or null if registration can proceed.
  DOMException* CheckCanRegisterTool(const String& name) const;
  // Serializing a tool's schemas can run script (e.g., a `toJSON()` method).
  // Returns the exception that registration must reject with if that script
  // made the document inactive or registered a tool named `name`, or null
  // otherwise.
  DOMException* RecheckCanRegisterTool(const String& name) const;
  // Registers a tool that passed the checks above, and returns the promise that
  // `registerTool()` returns. `natural_language_properties` is null if the tool
  // has none. `input_schema_for_validation` is the compiled form of the tool's
  // input schema, or null if the tool's input isn't validated.
  ScriptPromise<IDLUndefined> FinishRegisteringTool(
      ScriptState* script_state,
      const String& name,
      mojom::blink::NaturalLanguagePropertiesPtr natural_language_properties,
      const ToolSchema* input_schema_for_validation,
      V8ToolExecuteCallback* execute,
      const Vector<String>& exposed_to,
      const Vector<String>& composition_under_ancestors,
      AbortSignal* signal);

  // mojom::blink::ModelContext implementation:
  void NotifyToolChange() override;
  void NotifyObservedScriptToolsChanged(
      const FrameToken& observed_frame_token,
      Vector<mojom::blink::ExposedScriptToolPtr> tools) override;
  void ExecuteScriptTool(const ToolInvocationToken& invocation_id,
                         const ScriptToolToken& tool_id,
                         mojom::blink::ScriptToolDataPtr input,
                         ExecuteScriptToolCallback callback) override;
  void ResumeScriptTool(const ToolInvocationToken& invocation_id,
                        const ContinuationToken& token,
                        const String& tool_name,
                        const String& input_arguments,
                        ResumeScriptToolCallback callback) override;
  void CancelScriptTool(const ToolInvocationToken& invocation_id) override;

  // Returns registered tools, sorted by CodeUnitCompareLessThan().
  HeapVector<Member<const ToolData>> ListTools() const;

  // Returns the tool registered under `name`, or null if there is none. Tools
  // are keyed by `tool_id`, and `name` is only unique among the tools that are
  // registered at any given moment, so this is a linear scan. The number of
  // tools a document registers is small.
  ToolData* FindToolDataByName(const String& name) const;
  // Returns the tool registered with `tool_id`, or null if there is none.
  ToolData* FindToolDataById(const ScriptToolToken& tool_id) const;

  void OnGetScriptToolsCompleted(
      ScriptPromiseResolver<IDLSequence<Tool>>* resolver,
      Vector<mojom::blink::ExposedScriptToolPtr> tools);

  template <ToolExecutionResultIDLType IDLResolvedType>
  void OnExecuteScriptToolCompleted(
      ScriptPromiseResolver<IDLResolvedType>* resolver,
      std::unique_ptr<ScopedAbortState> abort_state,
      mojom::blink::ScriptToolDataPtr result,
      std::optional<mojom::blink::ExecuteRemoteScriptToolError> error,
      mojom::blink::ScriptToolRejectionPtr rejection);

  // Executes any registered tool, with or without natural language properties.
  // `input` must be JSON if and only if the tool has natural language
  // properties (if it's still registered).
  bool ExecuteToolInternal(ToolInvocationToken invocation_id,
                           const ScriptToolToken& tool_id,
                           ToolPayload input,
                           ToolExecutedWithPayloadCallback tool_executed_cb);
  void ExecuteDeclarativeTool(DeclarativeWebMCPTool* tool,
                              ToolInvocationToken invocation_id,
                              const ScriptToolToken& tool_id,
                              const String& input_arguments,
                              AbortController* abort_controller,
                              ToolExecutedWithPayloadCallback tool_executed_cb);
  // Returns false, without invoking `tool_function`, if `input` is not a JSON
  // object (or, when `input_schema_for_validation` is non-null, doesn't match
  // it), or a structured clone of an object that can be deserialized in
  // `tool_function`'s realm. The result uses the same encoding as `input`.
  bool ExecuteV8Tool(V8ToolExecuteCallback* tool_function,
                     ToolInvocationToken invocation_id,
                     std::optional<ScriptToolToken> tool_id,
                     const String& name,
                     ToolPayload input,
                     const ToolSchema* input_schema_for_validation,
                     AbortController* abort_controller,
                     bool is_resumed,
                     ToolExecutedWithPayloadCallback tool_executed_cb);

  void OnToolFailed(ToolExecutedWithPayloadCallback callback,
                    const ToolInvocationToken& invocation_id,
                    ScriptToolError&& error,
                    bool is_natural_language_tool);

  // `rejection` is set only when `result` is an error because the tool's
  // `execute()` callback rejected; see `ScriptToolError::rejection`.
  void OnToolExecuted(
      const ToolInvocationToken& invocation_id,
      base::expected<ToolPayload, std::pair<ScriptValue, ScriptState*>> result,
      std::optional<ToolRejection> rejection = std::nullopt);

  void OnRequestContinuationTokenCompleted(
      ScriptPromiseResolver<IDLString>* resolver,
      const ToolInvocationToken& invocation_id,
      const std::optional<ContinuationToken>& token);

  void OnRedeemContinuationTokenCompleted(const ContinuationToken& token,
                                          bool accepted);
  void RunResumedScriptTool(V8ToolExecuteCallback* v8_tool_function,
                            const ToolInvocationToken& invocation_id,
                            const ContinuationToken& token,
                            const String& tool_name,
                            const String& input_arguments,
                            ResumeScriptToolCallback callback);

  void MaybeRecordToolCount();

  // Called when `pending` settles and when it expires. Returns false if it
  // already stopped keeping tools not ready.
  bool StopWaitingOnPromise(PendingWaitForToolsPromise* pending);

  void DispatchToolActivatedEvent(const String& tool_name);
  void DispatchToolCancelEvent(const String& tool_name);

  HeapHashMap<ScriptToolToken, Member<ToolData>> tool_map_;

  struct PendingResumption final : public GarbageCollected<PendingResumption> {
    PendingResumption(V8ToolExecuteCallback* execute_callback,
                      ScriptPromiseResolver<IDLUndefined>* resolver)
        : execute_callback(execute_callback), resolver(resolver) {}

    void Trace(Visitor* visitor) const;

    Member<V8ToolExecuteCallback> execute_callback;
    // Cleared once `OnRedeemContinuationTokenCompleted()` resolves the
    // `resumeTool()` Promise. The browser always sends that reply before
    // `ResumeScriptTool()`, which removes this entry.
    Member<ScriptPromiseResolver<IDLUndefined>> resolver;
  };
  // Keyed by the token's canonical lowercase string; see
  // `ContinuationTokenKey()`.
  HeapHashMap<String, Member<PendingResumption>> pending_resumptions_;

  struct PendingExecution final : public GarbageCollected<PendingExecution> {
    PendingExecution(String tool_name,
                     std::optional<ScriptToolToken> tool_id,
                     ToolExecutedWithPayloadCallback callback,
                     AbortController* abort_controller,
                     bool is_resumed,
                     bool is_natural_language_tool)
        : tool_name(std::move(tool_name)),
          tool_id(tool_id),
          callback(std::move(callback)),
          abort_controller(abort_controller),
          is_resumed(is_resumed),
          is_natural_language_tool(is_natural_language_tool) {}

    void Trace(Visitor* visitor) const;
    String tool_name;
    // The tool being executed. Used to look the tool back up in `tool_map_`,
    // which `tool_name` cannot safely do, since the name may since have been
    // taken by a different tool. Null for resumed continuation steps, which are
    // not associated with a registered tool.
    std::optional<ScriptToolToken> tool_id;
    ToolExecutedWithPayloadCallback callback;
    // Created for every tool execution; never null.
    Member<AbortController> abort_controller;
    bool is_resumed = false;
    // DevTools only shows tools with natural language properties. The tool may
    // be unregistered by the time it responds, so this is recorded when the
    // execution starts.
    bool is_natural_language_tool = false;
  };
  HeapHashMap<ToolInvocationToken, Member<PendingExecution>>
      pending_executions_;

  Vector<CrossDocumentScriptToolResultCallback>
      cross_document_result_callbacks_;

  Member<Document> document_;
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  HeapMojoRemote<mojom::blink::ScriptToolHost> script_tool_host_remote_;
  HeapMojoAssociatedRemote<mojom::blink::ModelContextHost>
      model_context_host_remote_;
  HeapMojoAssociatedReceiver<mojom::blink::ModelContext, ModelContext>
      model_context_receiver_{this, nullptr};

  // true when there is a pending or completed task to record the number
  // of registered tools.
  bool will_record_tool_count_ = false;

  // `waitForToolsUntil()` calls whose promise has neither settled nor expired
  // yet. This document's tools are ready while this is empty.
  HeapHashSet<Member<PendingWaitForToolsPromise>> pending_wait_for_tools_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_MODEL_CONTEXT_H_
