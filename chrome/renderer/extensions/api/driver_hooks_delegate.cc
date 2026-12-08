// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/extensions/api/driver_hooks_delegate.h"

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "extensions/common/mojom/message_port.mojom-shared.h"
#include "extensions/renderer/api/messaging/gin_port.h"
#include "extensions/renderer/api/messaging/message_target.h"
#include "extensions/renderer/api/messaging/native_renderer_messaging_service.h"
#include "extensions/renderer/bindings/api_binding_util.h"
#include "extensions/renderer/get_script_context.h"
#include "extensions/renderer/script_context.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-local-handle.h"

namespace extensions {

namespace {

using RequestResult = APIBindingHooks::RequestResult;

constexpr char kConnect[] = "driver.connect";

}  // namespace

DriverHooksDelegate::DriverHooksDelegate(
    NativeRendererMessagingService* messaging_service)
    : messaging_service_(messaging_service) {}

DriverHooksDelegate::~DriverHooksDelegate() = default;

RequestResult DriverHooksDelegate::HandleRequest(
    const std::string& method_name,
    const APISignature* signature,
    v8::Local<v8::Context> context,
    v8::LocalVector<v8::Value>* arguments,
    const APITypeReferenceMap& refs) {
  if (method_name != kConnect) {
    return RequestResult(RequestResult::NOT_HANDLED);
  }

  std::optional<RequestResult> parse_error =
      binding::ParseArgumentsForHook(*signature, context, arguments, refs);
  if (parse_error) {
    return std::move(*parse_error);
  }

  DCHECK(arguments->empty());

  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);
  GinPort* port = messaging_service_->Connect(
      script_context, MessageTarget::ForDriver(),
      /*channel_name=*/std::string(), mojom::SerializationFormat::kJson);
  if (!port) {
    return RequestResult(RequestResult::CONTEXT_INVALIDATED);
  }

  RequestResult result(RequestResult::HANDLED);
  result.return_value =
      port->GetWrapper(script_context->isolate()).ToLocalChecked();
  return result;
}

}  // namespace extensions
