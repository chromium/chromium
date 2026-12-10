// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/renderer/api/dom_hooks_delegate.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/notreached.h"
#include "extensions/renderer/bindings/api_binding_util.h"
#include "extensions/renderer/get_script_context.h"
#include "extensions/renderer/script_context.h"
#include "extensions/renderer/worker_thread_util.h"
#include "third_party/blink/public/web/web_element.h"
#include "v8/include/v8-primitive.h"

namespace extensions {

DOMHooksDelegate::DOMHooksDelegate() = default;
DOMHooksDelegate::~DOMHooksDelegate() = default;

APIBindingHooks::RequestResult DOMHooksDelegate::HandleRequest(
    const std::string& method_name,
    const APISignature* signature,
    v8::Local<v8::Context> context,
    v8::LocalVector<v8::Value>* arguments,
    const APITypeReferenceMap& refs) {
  using RequestResult = APIBindingHooks::RequestResult;

  if (std::optional<RequestResult> parse_error = binding::ParseArgumentsForHook(
          *signature, context, arguments, refs)) {
    return std::move(*parse_error);
  }

  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);

  RequestResult result(RequestResult::HANDLED);
  if (method_name == "dom.openOrClosedShadowRoot") {
    CHECK(!arguments->empty());
    result.return_value = OpenOrClosedShadowRoot(script_context, *arguments);
  } else {
    NOTREACHED();
  }

  return result;
}

v8::Local<v8::Value> DOMHooksDelegate::OpenOrClosedShadowRoot(
    ScriptContext* script_context,
    const v8::LocalVector<v8::Value>& parsed_arguments) {
  DCHECK(script_context->extension());
  DCHECK(parsed_arguments[0]->IsObject());

  // DOM nodes (and `blink::WebElement`/`blink::WebNode`) only exist on the main
  // thread.
  if (worker_thread_util::IsWorkerThread()) {
    return v8::Null(script_context->isolate());
  }

  blink::WebElement element = blink::WebElement::FromV8Value(
      script_context->isolate(), parsed_arguments[0]);
  if (element.IsNull())
    return v8::Null(script_context->isolate());

  blink::WebNode shadow_root = element.OpenOrClosedShadowRoot();
  if (shadow_root.IsNull())
    return v8::Null(script_context->isolate());

  return shadow_root.ToV8Value(script_context->isolate());
}

}  // namespace extensions
