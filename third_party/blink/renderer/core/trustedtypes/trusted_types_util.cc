// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"

#include <optional>

#include "base/compiler_specific.h"
#include "base/notreached.h"
#include "base/unguessable_token.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/reporting/reporting.mojom-blink.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/bindings/core/v8/isolated_world_csp.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_sanitizer_config.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_set_html_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_set_html_unsafe_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_sanitizer_sanitizerconfig_sanitizerpresets.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_sethtmlunsafeoptions_trustedhtmlparseroptions.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_string_trustedhtml.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_string_trustedscript.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_stringlegacynulltoemptystring_trustedhtml.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_stringlegacynulltoemptystring_trustedscript.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_trustedhtml_trustedscript_trustedscripturl.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_trustedscripturl_usvstring.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/html/parser/fragment_parser.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/exception_metadata.h"
#include "third_party/blink/renderer/core/inspector/identifiers_factory.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/script/script_element_base.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_html.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_html_parser_options.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_script.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_script_url.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_type_policy.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_type_policy_factory.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

namespace {

enum TrustedTypeViolationKind {
  kTrustedHTMLAssignment,
  kTrustedScriptAssignment,
  kTrustedScriptURLAssignment,
  kTrustedHTMLAssignmentAndDefaultPolicyFailed,
  kTrustedHTMLAssignmentAndNoDefaultPolicyExisted,
  kTrustedScriptAssignmentAndDefaultPolicyFailed,
  kTrustedScriptAssignmentAndNoDefaultPolicyExisted,
  kTrustedScriptURLAssignmentAndDefaultPolicyFailed,
  kTrustedScriptURLAssignmentAndNoDefaultPolicyExisted,
  kNavigateToJavascriptURL,
  kNavigateToJavascriptURLAndDefaultPolicyFailed,
  kNavigateToJavascriptURLAndDefaultPolicyCreatedInvalidURL,
  kScriptExecution,
  kScriptExecutionAndDefaultPolicyFailed,
  kTrustedHTMLParserOptionsTransform,
  kTrustedHTMLParserOptionsTransformAndNoDefaultPolicyExisted,
  kTrustedHTMLParserOptionsTransformAndDefaultPolicyFailed,
};

// Strings to support building a sample, used in:
// https://www.w3.org/TR/trusted-types/#should-block-sink-type-mismatch
const char* kFunctionAnonymousPrefix = "(function anonymous";
const char* kAsyncFunctionAnonymousPrefix = "(async function anonymous";
const char* kGeneratorAnonymousPrefix = "(function* anonymous";
const char* kAsyncGeneratorAnonymousPrefix = "(async function* anonymous";

const char kFunctionConstructorFailureConsoleMessage[] =
    "The JavaScript Function constructor does not accept TrustedString "
    "arguments. See https://github.com/w3c/webappsec-trusted-types/wiki/"
    "Trusted-Types-for-function-constructor for more information.";

const char kScriptExecutionTrustedTypeFailConsoleMessage[] =
    "This document requires 'TrustedScript' assignment. "
    "An HTMLScriptElement was directly modified and will not be executed.";

const char* GetMessage(TrustedTypeViolationKind kind) {
  switch (kind) {
    case kTrustedHTMLAssignment:
      return "This document requires 'TrustedHTML' assignment.";
    case kTrustedScriptAssignment:
      return "This document requires 'TrustedScript' assignment.";
    case kTrustedScriptURLAssignment:
      return "This document requires 'TrustedScriptURL' assignment.";
    case kTrustedHTMLAssignmentAndDefaultPolicyFailed:
      return "This document requires 'TrustedHTML' assignment and the "
             "'default' policy failed to execute.";
    case kTrustedHTMLAssignmentAndNoDefaultPolicyExisted:
      return "This document requires 'TrustedHTML' assignment and no "
             "'default' policy for 'TrustedHTML' has been defined.";
    case kTrustedScriptAssignmentAndDefaultPolicyFailed:
      return "This document requires 'TrustedScript' assignment and the "
             "'default' policy failed to execute.";
    case kTrustedScriptAssignmentAndNoDefaultPolicyExisted:
      return "This document requires 'TrustedScript' assignment and no "
             "'default' policy for 'TrustedScript' has been defined.";
    case kTrustedScriptURLAssignmentAndDefaultPolicyFailed:
      return "This document requires 'TrustedScriptURL' assignment and the "
             "'default' policy failed to execute.";
    case kTrustedScriptURLAssignmentAndNoDefaultPolicyExisted:
      return "This document requires 'TrustedScriptURL' assignment and no "
             "'default' policy for 'TrustedScriptURL' has been defined.";
    case kNavigateToJavascriptURL:
      return "This document requires 'TrustedScript' assignment. "
             "Navigating to a javascript:-URL is equivalent to a "
             "'TrustedScript' assignment.";
    case kNavigateToJavascriptURLAndDefaultPolicyFailed:
      return "This document requires 'TrustedScript' assignment. "
             "Navigating to a javascript:-URL is equivalent to a "
             "'TrustedScript' assignment and the 'default' policy failed to"
             "execute.";
    case kNavigateToJavascriptURLAndDefaultPolicyCreatedInvalidURL:
      return "This document requires 'TrustedScript' assignment. "
             "Navigating to a javascript:-URL is equivalent to a "
             "'TrustedScript' assignment and the 'default' policy created an "
             "invalid URL.";
    case kScriptExecution:
      return "This document requires 'TrustedScript' assignment. "
             "This script element was modified without use of TrustedScript "
             "assignment.";
    case kScriptExecutionAndDefaultPolicyFailed:
      return "This document requires 'TrustedScript' assignment. "
             "This script element was modified without use of TrustedScript "
             "assignment and the 'default' policy failed to execute.";
    case kTrustedHTMLParserOptionsTransform:
      CHECK(RuntimeEnabledFeatures::TrustedTypesCreateParserOptionsEnabled());
      return "This document requires 'TrustedHTMLParserOptions' assignment.";
    case kTrustedHTMLParserOptionsTransformAndNoDefaultPolicyExisted:
      CHECK(RuntimeEnabledFeatures::TrustedTypesCreateParserOptionsEnabled());
      return "The TrustedHTMLParserOptions parser options transform failed and "
             "no "
             "'default' policy for 'TrustedHTMLParserOptions' has been "
             "defined.";
    case kTrustedHTMLParserOptionsTransformAndDefaultPolicyFailed:
      CHECK(RuntimeEnabledFeatures::TrustedTypesCreateParserOptionsEnabled());
      return "The TrustedHTMLParserOptions parser options transform failed and "
             "the "
             "'default' policy failed to execute.";
  }
  NOTREACHED();
}

String GetSamplePrefix(const AtomicString& interface_name,
                       const AtomicString& property_name,
                       const String& value) {
  // We have two sample formats, one for eval and one for assignment.
  // If we don't have the required values being passed in, just leave the
  // sample empty.
  StringBuilder sample_prefix;
  if (interface_name.empty()) {
    // No interface name? Then we have no prefix to use.
  } else if (interface_name == trusted_types_names::kEval) {
    bool is_function = value.starts_with(kFunctionAnonymousPrefix) ||
                       value.starts_with(kAsyncFunctionAnonymousPrefix) ||
                       value.starts_with(kGeneratorAnonymousPrefix) ||
                       value.starts_with(kAsyncGeneratorAnonymousPrefix);
    sample_prefix.Append(is_function ? trusted_types_names::kFunction
                                     : trusted_types_names::kEval);
  } else if ((interface_name == trusted_types_names::kWorker ||
              interface_name == trusted_types_names::kSharedWorker) &&
             !property_name.empty()) {
    // Worker/SharedWorker constructor has nullptr as property_name.
    sample_prefix.Append(interface_name);
    sample_prefix.Append(" constructor");
  } else if (!interface_name.empty() && !property_name.empty()) {
    sample_prefix.Append(interface_name);
    sample_prefix.Append(" ");
    sample_prefix.Append(property_name);
  }
  return sample_prefix.ReleaseString();
}

const char* GetElementName(const ScriptElementBase::Type type) {
  switch (type) {
    case ScriptElementBase::Type::kHTMLScriptElement:
      return "HTMLScriptElement";
    case ScriptElementBase::Type::kSVGScriptElement:
      return "SVGScriptElement";
  }
  NOTREACHED();
}

HeapVector<ScriptValue> GetDefaultCallbackArgs(
    v8::Isolate* isolate,
    const char* type,
    const AtomicString& interface_name,
    const AtomicString& property_name,
    const String& value = g_empty_string) {
  HeapVector<ScriptValue> args;
  args.push_back(ScriptValue(isolate, V8String(isolate, type)));
  args.push_back(ScriptValue(
      isolate, V8String(isolate, GetSamplePrefix(interface_name, property_name,
                                                 value))));
  return args;
}

// Result of CheckTrustedTypesRequired(). `world` is only meaningful if
// `required` is true: for windows it is the main or isolated world whose
// TrustedTypePolicyFactory and ContentSecurityPolicy apply; it is null only
// for non-window contexts (workers, worklets, ShadowRealms), which have a
// single world and ignore it.
struct TrustedTypesCheckResult {
  STACK_ALLOCATED();

 public:
  bool required = false;
  const DOMWrapperWorld* world = nullptr;
};

// Returns whether Trusted Types are required for the world that is currently
// running script in `execution_context`, together with that world, so callers
// don't query the current world a second time.
TrustedTypesCheckResult CheckTrustedTypesRequired(
    const ExecutionContext* execution_context) {
  if (!execution_context) {
    return {};
  }
  if (!execution_context->IsWindow()) {
    // Only windows have isolated worlds.
    return {.required = execution_context->RequireTrustedTypes(),
            .world = nullptr};
  }
  if (!DOMWrapperWorld::NonMainWorldsExistInMainThread()) {
    if (!execution_context->RequireTrustedTypes()) {
      return {};
    }
    // Without non-main worlds, the current world is either the main world or
    // null (outside V8); both resolve to the main world.
    return {
        .required = true,
        .world = &DOMWrapperWorld::MainWorld(execution_context->GetIsolate()),
    };
  }
  // O(1) fast path: neither the main world nor any isolated-world CSP requires
  // Trusted Types, so don't query the current world at all.
  if (!execution_context->RequireTrustedTypes() &&
      !IsolatedWorldCSP::Get().MayRequireTrustedTypes()) {
    return {};
  }
  const DOMWrapperWorld* world = execution_context->GetCurrentWorld();
  if (!world) {
    // No V8 context is active (C++-initiated call); the main world applies.
    world = &DOMWrapperWorld::MainWorld(execution_context->GetIsolate());
  }
  if (!execution_context->RequireTrustedTypesForWorld(*world)) {
    return {};
  }
  return {.required = true, .world = world};
}

// `world` is null only for non-window contexts.
TrustedTypePolicyFactory* GetTrustedTypes(
    const ExecutionContext* execution_context,
    const DOMWrapperWorld* world) {
  return world ? execution_context->GetTrustedTypesForWorld(*world)
               : execution_context->GetTrustedTypes();
}

// Handle failure of a Trusted Type assignment.
//
// If trusted type assignment fails, we need to
// - report the violation via CSP
// - increment the appropriate counter,
// - raise a JavaScript exception (if enforced).
//
// Returns whether the failure should be enforced.
bool TrustedTypeFail(TrustedTypeViolationKind kind,
                     const ExecutionContext* execution_context,
                     const DOMWrapperWorld* world,
                     const AtomicString& interface_name,
                     const AtomicString& property_name,
                     ExceptionState& exception_state,
                     const String& value) {
  if (!execution_context) {
    return true;
  }

  // Only windows and workers have a TrustedTypePolicyFactory; other contexts
  // (e.g., WorkletGlobalScope and NullExecutionContext) return nullptr.
  if (TrustedTypePolicyFactory* trusted_types =
          GetTrustedTypes(execution_context, world)) {
    trusted_types->CountTrustedTypeAssignmentError();
  }

  String prefix = GetSamplePrefix(interface_name, property_name, value);

  // https://www.w3.org/TR/trusted-types/#should-block-sink-type-mismatch step 3
  size_t strip = 0;
  if (prefix == "Function") {
    if (value.starts_with(kFunctionAnonymousPrefix)) {
      strip = strlen(kFunctionAnonymousPrefix);
    } else if (value.starts_with(kAsyncFunctionAnonymousPrefix)) {
      strip = strlen(kAsyncFunctionAnonymousPrefix);
    } else if (value.starts_with(kGeneratorAnonymousPrefix)) {
      strip = strlen(kGeneratorAnonymousPrefix);
    } else if (value.starts_with(kAsyncGeneratorAnonymousPrefix)) {
      strip = strlen(kAsyncGeneratorAnonymousPrefix);
    }
  }

  // This issue_id is used to generate a link in the DevTools front-end from
  // the JavaScript TypeError to the inspector issue which is reported by
  // ContentSecurityPolicy::ReportViolation via the call to
  // AllowTrustedTypeAssignmentFailure below.
  base::UnguessableToken issue_id = base::UnguessableToken::Create();
  ContentSecurityPolicy* csp = const_cast<ExecutionContext*>(execution_context)
                                   ->GetContentSecurityPolicyForWorld(world);
  CHECK(csp);
  bool allow = csp->AllowTrustedTypeAssignmentFailure(
      GetMessage(kind),
      strip ? value.substr(static_cast<wtf_size_t>(strip)) : value, prefix,
      issue_id);

  // TODO(1087743): Add a console message for Trusted Type-related Function
  // constructor failures, to warn the developer of the outstanding issues
  // with TT and Function  constructors. This should be removed once the
  // underlying issue has been fixed.
  if (prefix == "Function" && !allow &&
      !RuntimeEnabledFeatures::TrustedTypesUseCodeLikeEnabled()) {
    DCHECK(kind == kTrustedScriptAssignment ||
           kind == kTrustedScriptAssignmentAndDefaultPolicyFailed ||
           kind == kTrustedScriptAssignmentAndNoDefaultPolicyExisted);
    csp->LogToConsole(MakeGarbageCollected<ConsoleMessage>(
        mojom::blink::ConsoleMessageSource::kRecommendation,
        mojom::blink::ConsoleMessageLevel::kInfo,
        kFunctionConstructorFailureConsoleMessage));
  }
  probe::OnContentSecurityPolicyViolation(
      const_cast<ExecutionContext*>(execution_context),
      ContentSecurityPolicyViolationType::kTrustedTypesSinkViolation);

  if (!allow) {
    v8::Isolate* isolate = execution_context->GetIsolate();
    TryRethrowScope rethrow_scope(isolate, exception_state);
    auto exception =
        V8ThrowException::CreateTypeError(isolate, GetMessage(kind));
    MaybeAssociateExceptionMetaData(exception, "issueId",
                                    IdentifiersFactory::IdFromToken(issue_id));
    V8ThrowException::ThrowException(isolate, exception);
  }
  return !allow;
}

TrustedTypePolicy* GetDefaultPolicy(const ExecutionContext* execution_context,
                                    const DOMWrapperWorld* world) {
  DCHECK(execution_context);
  TrustedTypePolicyFactory* trusted_types =
      GetTrustedTypes(execution_context, world);
  return trusted_types ? trusted_types->defaultPolicy() : nullptr;
}

// Functionally identical to TrustedTypesCheckForScript(const String&, ..), but
// to be called outside of regular script execution. This is required for both
// GetStringForScriptExecution & TrustedTypesCheckForJavascriptURLinNavigation,
// and has a number of additional parameters to enable proper error reporting
// for each case.
String GetStringFromScriptHelper(
    const String& script,
    ExecutionContext* context,
    const DOMWrapperWorld& world,
    // Parameters to customize error messages:
    const AtomicString& interface_name,
    const AtomicString& property_name,
    TrustedTypeViolationKind violation_kind,
    TrustedTypeViolationKind violation_kind_when_default_policy_failed,
    bool do_javascript_url_check) {
  if (!context) {
    return script;
  }
  if (!context->RequireTrustedTypesForWorld(world)) {
    return script;
  }

  // Set up JS context & friends.
  //
  // All other functions in here are expected to be called during JS execution,
  // where naturally everything is properly set up for more JS execution.
  // This one is called during navigation, and thus needs to do a bit more
  // work. We need two JavaScript-ish things:
  // - TrustedTypeFail expects an ExceptionState, which it will use to throw
  //   an exception. In our case, we will always clear the exception (as there
  //   is no user script to pass it to), and we only use this as a signalling
  //   mechanism.
  // - If the default policy applies, we need to execute the JS callback.
  //   Unlike the various ScriptController::Execute* and ..::Eval* methods,
  //   we are not executing a source String, but an already compiled callback
  //   function.
  v8::HandleScope handle_scope(context->GetIsolate());
  ScriptState* script_state =
      ToScriptState(context, const_cast<DOMWrapperWorld&>(world));
  if (!script_state) {
    // Can happen when the initiator context has been detached before the URL
    // has executed, so we cannot invoke any default policy or throw in its
    // realm. Fail closed if Trusted Types is enforced for `world`; in
    // report-only mode allow execution to proceed.
    ContentSecurityPolicy* csp =
        context->GetContentSecurityPolicyForWorld(&world);
    if (!csp || csp->RequiresTrustedTypesEnforcing()) {
      return String();
    }
    return script;
  }
  ScriptState::Scope script_state_scope(script_state);
  DCHECK_EQ(context->GetCurrentWorld(), &world);
  DummyExceptionStateForTesting exception_state;

  TrustedTypePolicy* default_policy = GetDefaultPolicy(context, &world);
  if (!default_policy) {
    if (TrustedTypeFail(violation_kind, context, &world, interface_name,
                        property_name, exception_state, script)) {
      return String();
    }
    return script;
  }

  TrustedScript* result = default_policy->createScriptInternal(
      context->GetIsolate(), script,
      GetDefaultCallbackArgs(context->GetIsolate(), "TrustedScript",
                             interface_name, property_name, script),
      exception_state);
  if (!result) {
    return String();
  }

  if (result->toString().IsNull()) {
    if (TrustedTypeFail(violation_kind_when_default_policy_failed, context,
                        &world, interface_name, property_name, exception_state,
                        script)) {
      return String();
    }
    return script;
  }

  // https://w3c.github.io/trusted-types/dist/spec/#require-trusted-types-for-pre-navigation-check
  // steps 5 + 6. The spec assumes that the return value will include the
  // "javascript:" URL designator, but our implementation assumes it's
  // stripped. Thus we'll add the prefix here, but will return the string
  // without.
  if (do_javascript_url_check &&
      !KURL(StrCat({"javascript:", result->toString()})).IsValid()) {
    if (TrustedTypeFail(
            kNavigateToJavascriptURLAndDefaultPolicyCreatedInvalidURL, context,
            &world, interface_name, property_name, exception_state, script)) {
      return String();
    }
    return script;
  }

  return result->toString();
}

}  // namespace

bool RequireTrustedTypesCheck(const ExecutionContext* execution_context) {
  return CheckTrustedTypesRequired(execution_context).required;
}

String TrustedTypesCheckForHTML(const String& html,
                                const ExecutionContext* execution_context,
                                const AtomicString& interface_name,
                                const AtomicString& property_name,
                                ExceptionState& exception_state) {
  // https://w3c.github.io/trusted-types/dist/spec/#abstract-opdef-process-value-with-a-default-policy
  auto [require_trusted_type, world] =
      CheckTrustedTypesRequired(execution_context);
  if (!require_trusted_type) {
    return html;
  }

  TrustedTypePolicy* default_policy =
      GetDefaultPolicy(execution_context, world);
  if (!default_policy) {
    if (TrustedTypeFail(kTrustedHTMLAssignment, execution_context, world,
                        interface_name, property_name, exception_state, html)) {
      return g_empty_string;
    }
    return html;
  }

  if (!default_policy->HasCreateHTML()) {
    if (TrustedTypeFail(kTrustedHTMLAssignmentAndNoDefaultPolicyExisted,
                        execution_context, world, interface_name, property_name,
                        exception_state, html)) {
      return g_empty_string;
    } else {
      return html;
    }
  }
  // TODO(ajwong): This can be optimized to avoid a AddRef in the
  // StringCache::CreateStringAndInsertIntoCache() also, but it's a hard mess.
  // Punt for now.
  TrustedHTML* result = default_policy->createHTMLInternal(
      execution_context->GetIsolate(), html,
      GetDefaultCallbackArgs(execution_context->GetIsolate(), "TrustedHTML",
                             interface_name, property_name),
      exception_state);
  if (exception_state.HadException()) {
    return g_empty_string;
  }

  // Step 4: Handle null-ish string result.
  if (result->toString().IsNull()) {
    if (TrustedTypeFail(kTrustedHTMLAssignmentAndDefaultPolicyFailed,
                        execution_context, world, interface_name, property_name,
                        exception_state, html)) {
      return g_empty_string;
    } else {
      return html;
    }
  }

  return result->toString();
}

String TrustedTypesCheckForScript(const String& script,
                                  const ExecutionContext* execution_context,
                                  const AtomicString& interface_name,
                                  const AtomicString& property_name,
                                  ExceptionState& exception_state) {
  // https://w3c.github.io/trusted-types/dist/spec/#abstract-opdef-process-value-with-a-default-policy
  auto [require_trusted_type, world] =
      CheckTrustedTypesRequired(execution_context);
  if (!require_trusted_type) {
    return script;
  }

  TrustedTypePolicy* default_policy =
      GetDefaultPolicy(execution_context, world);
  if (!default_policy) {
    if (TrustedTypeFail(kTrustedScriptAssignment, execution_context, world,
                        interface_name, property_name, exception_state,
                        script)) {
      return g_empty_string;
    }
    return script;
  }

  if (!default_policy->HasCreateScript()) {
    if (TrustedTypeFail(kTrustedScriptAssignmentAndNoDefaultPolicyExisted,
                        execution_context, world, interface_name, property_name,
                        exception_state, script)) {
      return g_empty_string;
    } else {
      return script;
    }
  }
  // TODO(ajwong): This can be optimized to avoid a AddRef in the
  // StringCache::CreateStringAndInsertIntoCache() also, but it's a hard mess.
  // Punt for now.
  TrustedScript* result = default_policy->createScriptInternal(
      execution_context->GetIsolate(), script,
      GetDefaultCallbackArgs(execution_context->GetIsolate(), "TrustedScript",
                             interface_name, property_name, script),
      exception_state);
  DCHECK_EQ(!result, exception_state.HadException());
  if (exception_state.HadException()) {
    return g_empty_string;
  }

  // Step 4: Handle null-ish string result.
  if (result->toString().IsNull()) {
    if (TrustedTypeFail(kTrustedScriptAssignmentAndDefaultPolicyFailed,
                        execution_context, world, interface_name, property_name,
                        exception_state, script)) {
      return g_empty_string;
    } else {
      return script;
    }
  }

  return result->toString();
}

String TrustedTypesCheckForScriptURL(const String& script_url,
                                     const ExecutionContext* execution_context,
                                     const AtomicString& interface_name,
                                     const AtomicString& property_name,
                                     ExceptionState& exception_state) {
  // https://w3c.github.io/trusted-types/dist/spec/#abstract-opdef-process-value-with-a-default-policy
  auto [require_trusted_type, world] =
      CheckTrustedTypesRequired(execution_context);
  if (!require_trusted_type) {
    return script_url;
  }

  TrustedTypePolicy* default_policy =
      GetDefaultPolicy(execution_context, world);
  if (!default_policy) {
    if (TrustedTypeFail(kTrustedScriptURLAssignment, execution_context, world,
                        interface_name, property_name, exception_state,
                        script_url)) {
      return g_empty_string;
    }
    return script_url;
  }

  if (!default_policy->HasCreateScriptURL()) {
    if (TrustedTypeFail(kTrustedScriptURLAssignmentAndNoDefaultPolicyExisted,
                        execution_context, world, interface_name, property_name,
                        exception_state, script_url)) {
      return g_empty_string;
    } else {
      return script_url;
    }
  }
  // TODO(ajwong): This can be optimized to avoid a AddRef in the
  // StringCache::CreateStringAndInsertIntoCache() also, but it's a hard mess.
  // Punt for now.
  TrustedScriptURL* result = default_policy->createScriptURLInternal(
      execution_context->GetIsolate(), script_url,
      GetDefaultCallbackArgs(execution_context->GetIsolate(),
                             "TrustedScriptURL", interface_name, property_name),
      exception_state);

  if (exception_state.HadException()) {
    return g_empty_string;
  }

  // Step 4: Handle null-ish string result.
  if (result->toString().IsNull()) {
    if (TrustedTypeFail(kTrustedScriptURLAssignmentAndDefaultPolicyFailed,
                        execution_context, world, interface_name, property_name,
                        exception_state, script_url)) {
      return g_empty_string;
    } else {
      return script_url;
    }
  }

  return result->toString();
}

AtomicString TrustedTypesCheckFor(SpecificTrustedType type,
                                  const V8TrustedType* trusted,
                                  const ExecutionContext* execution_context,
                                  const AtomicString& interface_name,
                                  const AtomicString& property_name,
                                  ExceptionState& exception_state) {
  DCHECK(trusted);

  // Whatever happens below, we will need the string value:
  AtomicString value;
  bool does_type_match = false;
  switch (trusted->GetContentType()) {
    case V8TrustedType::ContentType::kTrustedHTML:
      value = AtomicString(trusted->GetAsTrustedHTML()->toString());
      does_type_match = type == SpecificTrustedType::kHTML;
      break;
    case V8TrustedType::ContentType::kTrustedScript:
      value = AtomicString(trusted->GetAsTrustedScript()->toString());
      does_type_match = type == SpecificTrustedType::kScript;
      break;
    case V8TrustedType::ContentType::kTrustedScriptURL:
      value = AtomicString(trusted->GetAsTrustedScriptURL()->toString());
      does_type_match = type == SpecificTrustedType::kScriptURL;
      break;
  }

  if (type == SpecificTrustedType::kNone || does_type_match) {
    return value;
  }

  // In all other cases: run the full check against the string value.
  return TrustedTypesCheckFor(type, std::move(value), execution_context,
                              interface_name, property_name, exception_state);
}

String TrustedTypesCheckForHTML(
    const V8UnionStringLegacyNullToEmptyStringOrTrustedHTML* value,
    const ExecutionContext* execution_context,
    const AtomicString& interface_name,
    const AtomicString& property_name,
    ExceptionState& exception_state) {
  if (!value) {
    return TrustedTypesCheckForHTML(g_empty_string, execution_context,
                                    interface_name, property_name,
                                    exception_state);
  }
  switch (value->GetContentType()) {
    case V8UnionStringLegacyNullToEmptyStringOrTrustedHTML::ContentType::
        kStringLegacyNullToEmptyString:
      return TrustedTypesCheckForHTML(
          value->GetAsStringLegacyNullToEmptyString(), execution_context,
          interface_name, property_name, exception_state);
    case V8UnionStringLegacyNullToEmptyStringOrTrustedHTML::ContentType::
        kTrustedHTML:
      return value->GetAsTrustedHTML()->toString();
  }
  NOTREACHED();
}

String TrustedTypesCheckForHTML(const V8UnionStringOrTrustedHTML* value,
                                const ExecutionContext* execution_context,
                                const AtomicString& interface_name,
                                const AtomicString& property_name,
                                ExceptionState& exception_state) {
  if (!value) {
    return TrustedTypesCheckForHTML(g_empty_string, execution_context,
                                    interface_name, property_name,
                                    exception_state);
  }
  switch (value->GetContentType()) {
    case V8UnionStringOrTrustedHTML::ContentType::kString:
      return TrustedTypesCheckForHTML(value->GetAsString(), execution_context,
                                      interface_name, property_name,
                                      exception_state);
    case V8UnionStringOrTrustedHTML::ContentType::kTrustedHTML:
      return value->GetAsTrustedHTML()->toString();
  }
  NOTREACHED();
}

[[nodiscard]] std::optional<FragmentParserOptions>
TrustedTypesCheckForParserOptions(FragmentParserOptions options,
                                  bool fail_if_default_policy_is_missing,
                                  const ExecutionContext* execution_context,
                                  const AtomicString& interface_name,
                                  const AtomicString& property_name,
                                  ExceptionState& exception_state) {
  if (options.IsTrusted()) {
    return options;
  }

  auto [require_trusted_type, world] =
      CheckTrustedTypesRequired(execution_context);
  if (!require_trusted_type) {
    return options;
  }

  const bool require_policy =
      fail_if_default_policy_is_missing || options.RequiresDefaultPolicy();

  auto* default_policy = GetDefaultPolicy(execution_context, world);
  if (!default_policy) {
    if (require_policy &&
        TrustedTypeFail(kTrustedHTMLParserOptionsTransform, execution_context,
                        world, interface_name, property_name, exception_state,
                        g_empty_string)) {
      return std::nullopt;
    }
    return options;
  }

  if (!default_policy->HasCreateParserOptions()) {
    if (require_policy &&
        TrustedTypeFail(
            kTrustedHTMLParserOptionsTransformAndNoDefaultPolicyExisted,
            execution_context, world, interface_name, property_name,
            exception_state, g_empty_string)) {
      return std::nullopt;
    }
    return options;
  }

  TrustedHTMLParserOptions* result = nullptr;
  {
    TryRethrowScope rethrow_scope(execution_context->GetIsolate(),
                                  exception_state);

    SetHTMLUnsafeOptions* unsafe_options_for_policy =
        SetHTMLUnsafeOptions::Create(execution_context->GetIsolate());
    unsafe_options_for_policy->setRunScripts(
        options.run_scripts() ==
        FragmentParserOptions::RunScripts::kRunScripts);
    auto* sanitizer = options.sanitizer_init();
    if (sanitizer) {
      if (sanitizer->IsSanitizer()) {
        Sanitizer* clone = Sanitizer::CreateEmpty();
        clone->setFrom(*sanitizer->GetAsSanitizer());
        sanitizer->Set(clone);
      }

      unsafe_options_for_policy->setSanitizer(sanitizer);
    }
    result = default_policy->createParserOptionsInternal(
        execution_context->GetIsolate(), unsafe_options_for_policy,
        GetDefaultCallbackArgs(execution_context->GetIsolate(),
                               "TrustedHTMLParserOptions", interface_name,
                               property_name),
        exception_state);
  }

  if (exception_state.HadException()) {
    return std::nullopt;
  }

  if (!result) {
    if (TrustedTypeFail(
            kTrustedHTMLParserOptionsTransformAndDefaultPolicyFailed,
            execution_context, world, interface_name, property_name,
            exception_state, g_empty_string)) {
      return std::nullopt;
    }
    return options;
  }

  return FragmentParserOptions(result);
}

String TrustedTypesCheckForFragment(const V8UnionStringOrTrustedHTML* html,
                                    FragmentParserOptions& resolved_options,
                                    const ExecutionContext* execution_context,
                                    const AtomicString& interface_name,
                                    const AtomicString& property_name,
                                    bool is_xml_document,
                                    ExceptionState& exception_state) {
  if (!is_xml_document &&
      RuntimeEnabledFeatures::TrustedTypesCreateParserOptionsEnabled()) {
    auto trusted_options = TrustedTypesCheckForParserOptions(
        resolved_options, /*fail_if_default_policy_is_missing=*/false,
        execution_context, interface_name, property_name, exception_state);
    if (!trusted_options) {
      return String();
    }
    resolved_options = *trusted_options;
  }

  if (html && html->IsTrustedHTML()) {
    return html->GetAsTrustedHTML()->toString();
  }

  const String raw_string = html ? html->GetAsString() : g_empty_string;

  if (!is_xml_document &&
      RuntimeEnabledFeatures::TrustedTypesCreateParserOptionsEnabled() &&
      resolved_options.IsTrusted()) {
    return raw_string;
  }

  return TrustedTypesCheckForHTML(raw_string, execution_context, interface_name,
                                  property_name, exception_state);
}

String TrustedTypesCheckForFragment(const V8UnionStringOrTrustedHTML* html,
                                    FragmentParserOptions& resolved_options,
                                    const ExecutionContext* execution_context,
                                    const AtomicString& interface_name,
                                    const AtomicString& property_name,
                                    ExceptionState& exception_state) {
  return TrustedTypesCheckForFragment(
      html, resolved_options, execution_context, interface_name, property_name,
      /*is_xml_document=*/false, exception_state);
}

std::tuple<String, FragmentParserOptions> TrustedTypesCheckForLegacyFragment(
    const V8UnionStringLegacyNullToEmptyStringOrTrustedHTML* html,
    const ExecutionContext* execution_context,
    const AtomicString& interface_name,
    const AtomicString& property_name,
    bool is_xml_document,
    ExceptionState& exception_state) {
  FragmentParserOptions resolved_options;
  if (!is_xml_document &&
      RuntimeEnabledFeatures::TrustedTypesCreateParserOptionsEnabled()) {
    auto trusted_options = TrustedTypesCheckForParserOptions(
        resolved_options, /*fail_if_default_policy_is_missing=*/false,
        execution_context, interface_name, property_name, exception_state);
    if (!trusted_options) {
      return {String(), FragmentParserOptions()};
    }
    resolved_options = *trusted_options;
  }

  if (html && html->IsTrustedHTML()) {
    return {html->GetAsTrustedHTML()->toString(), resolved_options};
  }

  const String raw_string =
      html ? html->GetAsStringLegacyNullToEmptyString() : g_empty_string;

  if (!is_xml_document &&
      RuntimeEnabledFeatures::TrustedTypesCreateParserOptionsEnabled() &&
      resolved_options.IsTrusted()) {
    return {raw_string, resolved_options};
  }

  String compliant_string =
      TrustedTypesCheckForHTML(raw_string, execution_context, interface_name,
                               property_name, exception_state);
  if (exception_state.HadException()) {
    return {String(), FragmentParserOptions()};
  }
  return {compliant_string, resolved_options};
}

std::optional<FragmentParserOptions> TrustedTypesCheckForStreaming(
    FragmentParserOptions options,
    const ExecutionContext* execution_context,
    const AtomicString& interface_name,
    const AtomicString& property_name,
    ExceptionState& exception_state) {
  auto result = TrustedTypesCheckForParserOptions(
      options, /*fail_if_default_policy_is_missing=*/true, execution_context,
      interface_name, property_name, exception_state);
  CHECK_EQ(result.has_value(), !exception_state.HadException());
  return result;
}

String TrustedTypesCheckForScript(const V8UnionStringOrTrustedScript* value,
                                  const ExecutionContext* execution_context,
                                  const AtomicString& interface_name,
                                  const AtomicString& property_name,
                                  ExceptionState& exception_state) {
  // To remain compatible with legacy behaviour, HTMLElement uses extended IDL
  // attributes to allow for nullable union of (DOMString or TrustedScript).
  // Thus, this method is required to handle the case where |!value|, unlike
  // the various similar methods in this file.
  if (!value) {
    return TrustedTypesCheckForScript(g_empty_string, execution_context,
                                      interface_name, property_name,
                                      exception_state);
  }

  switch (value->GetContentType()) {
    case V8UnionStringOrTrustedScript::ContentType::kString:
      return TrustedTypesCheckForScript(value->GetAsString(), execution_context,
                                        interface_name, property_name,
                                        exception_state);
    case V8UnionStringOrTrustedScript::ContentType::kTrustedScript:
      return value->GetAsTrustedScript()->toString();
  }

  NOTREACHED();
}

String TrustedTypesCheckForScript(
    const V8UnionStringLegacyNullToEmptyStringOrTrustedScript* value,
    const ExecutionContext* execution_context,
    const AtomicString& interface_name,
    const AtomicString& property_name,
    ExceptionState& exception_state) {
  // To remain compatible with legacy behaviour, HTMLElement uses extended IDL
  // attributes to allow for nullable union of (DOMString or TrustedScript).
  // Thus, this method is required to handle the case where |!value|, unlike
  // the various similar methods in this file.
  if (!value) {
    return TrustedTypesCheckForScript(g_empty_string, execution_context,
                                      interface_name, property_name,
                                      exception_state);
  }

  switch (value->GetContentType()) {
    case V8UnionStringLegacyNullToEmptyStringOrTrustedScript::ContentType::
        kStringLegacyNullToEmptyString:
      return TrustedTypesCheckForScript(
          value->GetAsStringLegacyNullToEmptyString(), execution_context,
          interface_name, property_name, exception_state);
    case V8UnionStringLegacyNullToEmptyStringOrTrustedScript::ContentType::
        kTrustedScript:
      return value->GetAsTrustedScript()->toString();
  }

  NOTREACHED();
}

String TrustedTypesCheckForScriptURL(
    const V8UnionTrustedScriptURLOrUSVString* value,
    const ExecutionContext* execution_context,
    const AtomicString& interface_name,
    const AtomicString& property_name,
    ExceptionState& exception_state) {
  if (!value) {
    return g_empty_string;
  }
  switch (value->GetContentType()) {
    case V8UnionTrustedScriptURLOrUSVString::ContentType::kUSVString:
      return TrustedTypesCheckForScriptURL(value->GetAsUSVString(),
                                           execution_context, interface_name,
                                           property_name, exception_state);
    case V8UnionTrustedScriptURLOrUSVString::ContentType::kTrustedScriptURL:
      return value->GetAsTrustedScriptURL()->toString();
  }
  NOTREACHED();
}

AtomicString TrustedTypesCheckFor(SpecificTrustedType type,
                                  AtomicString trusted,
                                  const ExecutionContext* execution_context,
                                  const AtomicString& interface_name,
                                  const AtomicString& property_name,
                                  ExceptionState& exception_state) {
  if (type == SpecificTrustedType::kNone) {
    return trusted;
  }

  switch (type) {
    case SpecificTrustedType::kHTML:
      return AtomicString(TrustedTypesCheckForHTML(
          std::move(trusted), execution_context, interface_name, property_name,
          exception_state));
    case SpecificTrustedType::kScript:
      return AtomicString(TrustedTypesCheckForScript(
          std::move(trusted), execution_context, interface_name, property_name,
          exception_state));
    case SpecificTrustedType::kScriptURL:
      return AtomicString(TrustedTypesCheckForScriptURL(
          std::move(trusted), execution_context, interface_name, property_name,
          exception_state));
    case SpecificTrustedType::kNone:
      NOTREACHED();  // This case is handled above.
  }
  NOTREACHED();
}

String CORE_EXPORT
GetStringForScriptExecution(const String& script,
                            const ScriptElementBase::Type type,
                            ExecutionContext* context) {
  if (!context) {
    return script;
  }
  CHECK(context->IsWindow());
  const DOMWrapperWorld* world = context->GetCurrentWorld();
  String value = GetStringFromScriptHelper(
      script, context,
      world ? *world : DOMWrapperWorld::MainWorld(context->GetIsolate()),
      AtomicString(GetElementName(type)), trusted_types_names::kText,
      kScriptExecution, kScriptExecutionAndDefaultPolicyFailed, false);
  if (!script.IsNull() && value.IsNull()) {
    context->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::blink::ConsoleMessageSource::kSecurity,
        mojom::blink::ConsoleMessageLevel::kError,
        kScriptExecutionTrustedTypeFailConsoleMessage));
  }
  return value;
}

String TrustedTypesCheckForJavascriptURLinNavigation(
    const String& javascript_url,
    ExecutionContext* context,
    const DOMWrapperWorld& world) {
  return GetStringFromScriptHelper(
      javascript_url, context, world, trusted_types_names::kLocation,
      trusted_types_names::kHref, kNavigateToJavascriptURL,
      kNavigateToJavascriptURLAndDefaultPolicyFailed, true);
}

String TrustedTypesCheckForExecCommand(
    const String& html,
    const ExecutionContext* execution_context,
    ExceptionState& exception_state) {
  return TrustedTypesCheckForHTML(
      html, execution_context, trusted_types_names::kDocument,
      trusted_types_names::kExecCommand, exception_state);
}

bool IsTrustedTypesEventHandlerAttribute(const QualifiedName& q_name) {
  return q_name.NamespaceURI().IsNull() &&
         TrustedTypePolicyFactory::IsEventHandlerAttributeName(
             q_name.LocalName());
}

String GetTrustedTypesLiteral(const ScriptValue& script_value,
                              ScriptState* script_state) {
  DCHECK(script_state);
  // TrustedTypes fromLiteral requires several checks, which are steps 1-3
  // in the "create a trusted type from literal algorithm". Ref:
  // https://w3c.github.io/trusted-types/dist/spec/#create-a-trusted-type-from-literal-algorithm

  // The core functionality here are the checks that we, indeed, have a
  // literal object. The key work is done by
  // v8::Context::HasTemplateLiteralObject, but we will additionally check that
  // we have an object, with a real (non-inherited) property 0 (but not 1),
  // whose value is a string.
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::Local<v8::Value> value = script_value.V8ValueFor(script_state);
  if (!context.IsEmpty() && !value.IsEmpty() &&
      context->HasTemplateLiteralObject(value) && value->IsObject()) {
    v8::Local<v8::Object> value_as_object = v8::Local<v8::Object>::Cast(value);
    v8::Local<v8::Value> first_value;
    if (value_as_object->HasRealIndexedProperty(context, 0).FromMaybe(false) &&
        !value_as_object->HasRealIndexedProperty(context, 1).FromMaybe(false) &&
        value_as_object->Get(context, 0).ToLocal(&first_value) &&
        first_value->IsString()) {
      v8::Local<v8::String> first_value_as_string =
          v8::Local<v8::String>::Cast(first_value);
      return ToCoreString(script_state->GetIsolate(), first_value_as_string);
    }
  }

  // Fall-through: Some of the required conditions didn't hold. Return a
  // null-string.
  return String();
}

}  // namespace blink
