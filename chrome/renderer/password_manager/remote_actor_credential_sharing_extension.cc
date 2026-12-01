// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/password_manager/remote_actor_credential_sharing_extension.h"

#include <optional>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/renderer/chrome_object_extensions_utils.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_thread.h"
#include "gin/arguments.h"
#include "gin/converter.h"
#include "gin/function_template.h"
#include "net/base/schemeful_site.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/web/web_document_loader.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "url/origin.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"

namespace {

constinit std::optional<bool> g_is_locked_to_site_override;

bool IsProcessLockedToSite() {
  return g_is_locked_to_site_override.has_value()
             ? *g_is_locked_to_site_override
             : blink::Platform::Current()->IsLockedToSite();
}

bool ShouldExposeRemoteActorCredentialSharingJavascriptApi(
    content::RenderFrame* render_frame) {
  if (!render_frame || !render_frame->IsMainFrame() ||
      render_frame->IsInFencedFrameTree()) {
    return false;
  }

  blink::WebLocalFrame* web_frame = render_frame->GetWebFrame();
  // Site isolation verification: Ensure the frame is locked to its site.
  if (!IsProcessLockedToSite()) {
    return false;
  }

  // Verify that the frame's security origin is allowed.
  url::Origin origin = url::Origin(web_frame->GetSecurityOrigin());
  return password_manager::IsRemoteActorCredentialSharingAllowedForOrigin(
      origin);
}

bool IsSameSiteWithOpener(blink::WebLocalFrame* web_frame) {
  if (!web_frame || !web_frame->Opener()) {
    return false;
  }
  return net::SchemefulSite::IsSameSite(
      url::Origin(web_frame->GetSecurityOrigin()),
      url::Origin(web_frame->Opener()->GetSecurityOrigin()));
}

}  // namespace

// static
void RemoteActorCredentialSharingExtension::Create(
    content::RenderFrame* render_frame) {
  new RemoteActorCredentialSharingExtension(render_frame);
}

// static
base::AutoReset<std::optional<bool>>
RemoteActorCredentialSharingExtension::SetIsLockedToSiteForTesting(
    bool is_locked_to_site) {
  CHECK_IS_TEST();
  return base::AutoReset<std::optional<bool>>(&g_is_locked_to_site_override,
                                              is_locked_to_site);
}

RemoteActorCredentialSharingExtension::RemoteActorCredentialSharingExtension(
    content::RenderFrame* render_frame)
    : content::RenderFrameObserver(render_frame) {}

RemoteActorCredentialSharingExtension::
    ~RemoteActorCredentialSharingExtension() = default;

void RemoteActorCredentialSharingExtension::DidCreateNewDocument() {
  remote_interface_.reset();
  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  blink::WebDocumentLoader* document_loader =
      web_frame ? web_frame->GetDocumentLoader() : nullptr;
  has_unconsumed_popup_activation_ =
      IsSameSiteWithOpener(web_frame) && document_loader &&
      document_loader->LastNavigationHadTransientUserActivation();
}

void RemoteActorCredentialSharingExtension::DidCreateScriptContext(
    v8::Local<v8::Context> context,
    int32_t world_id) {
  if (world_id != content::ISOLATED_WORLD_ID_GLOBAL) {
    return;
  }

  if (ShouldExposeRemoteActorCredentialSharingJavascriptApi(render_frame())) {
    Install(context);
  }
}

void RemoteActorCredentialSharingExtension::OnDestruct() {
  delete this;
}

void RemoteActorCredentialSharingExtension::Install(
    v8::Local<v8::Context> context) {
  v8::Isolate* isolate =
      render_frame()->GetWebFrame()->GetAgentGroupScheduler()->Isolate();
  v8::HandleScope handle_scope(isolate);

  v8::Local<v8::Object> chrome =
      content::GetOrCreateChromeObject(isolate, context);

  // Bind the requestAgentAuthentication JavaScript method to the C++
  // method templates.
  std::ignore = chrome->Set(
      context, gin::StringToV8(isolate, "requestAgentAuthentication"),
      gin::CreateFunctionTemplate(
          isolate, base::BindRepeating(&RemoteActorCredentialSharingExtension::
                                           RequestAgentAuthentication,
                                       weak_ptr_factory_.GetWeakPtr()))
          ->GetFunction(context)
          .ToLocalChecked());
}

void RemoteActorCredentialSharingExtension::RequestAgentAuthentication(
    gin::Arguments* args) {
  v8::Isolate* isolate = args->isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = isolate->GetCurrentContext();
  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  if (!web_frame || context.IsEmpty() ||
      context != web_frame->MainWorldScriptContext()) {
    if (!context.IsEmpty()) {
      args->ThrowTypeError("Invalid execution context.");
    }
    return;
  }

  // Parse and validate all arguments before consuming transient or popup user
  // activation so malformed calls throw without burning activation.
  const int arg_count = args->Length();
  if (arg_count != 4 && arg_count != 5) {
    args->ThrowTypeError("Invalid number of arguments.");
    return;
  }

  std::string gaia_id;
  std::string domain;
  std::string task_id;
  if (!args->GetNext(&gaia_id) || !args->GetNext(&domain) ||
      !args->GetNext(&task_id)) {
    args->ThrowTypeError("gaiaId, domain, and taskId must be strings.");
    return;
  }

  v8::Local<v8::Object> options_obj;
  if (arg_count == 5 && (!args->GetNext(&options_obj) ||
                         options_obj->IsArray() || options_obj->IsFunction())) {
    args->ThrowTypeError("options must be an object.");
    return;
  }

  v8::Local<v8::Function> callback_function;
  if (!args->GetNext(&callback_function)) {
    args->ThrowTypeError("callback must be a function.");
    return;
  }

  auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
  // Query `kRemoteActorCredentialSharingAlreadyConsented` only when an options
  // object is provided so 4-arg calls do not activate the field trial
  // prematurely. When disabled, 5-arg calls still succeed as 4-arg calls with
  // default options (i.e., `options` fields are ignored).
  if (!options_obj.IsEmpty() &&
      password_manager::features::
          RemoteActorCredentialSharingAlreadyConsentedEnabled()) {
    base::WeakPtr<RemoteActorCredentialSharingExtension> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    v8::Local<v8::Value> user_has_already_consented_val;
    if (!options_obj
             ->Get(context, gin::StringToV8(isolate, "userHasAlreadyConsented"))
             .ToLocal(&user_has_already_consented_val)) {
      // Property getter threw a JS exception; let V8 propagate it.
      return;
    }

    // Re-verify extension, frame, and context liveness in case a JS getter or
    // Proxy trap synchronously detached or navigated the frame.
    if (!weak_self || !render_frame()) {
      args->ThrowTypeError("Invalid execution context.");
      return;
    }
    web_frame = render_frame()->GetWebFrame();
    if (!web_frame || web_frame->MainWorldScriptContext() != context) {
      args->ThrowTypeError("Invalid execution context.");
      return;
    }

    if (!user_has_already_consented_val->IsUndefined()) {
      if (!user_has_already_consented_val->IsBoolean()) {
        args->ThrowTypeError(
            "options.userHasAlreadyConsented must be a boolean.");
        return;
      }
      options->user_has_already_consented =
          user_has_already_consented_val.As<v8::Boolean>()->Value();
    }
  }

  auto global_callback =
      std::make_unique<v8::Global<v8::Function>>(isolate, callback_function);

  // Require a transient user gesture, or a one-time fallback if this document
  // was opened in a popup with a same-site opener via a user-activated
  // navigation. Query `kRemoteActorCredentialSharingRequireUserActivation` only
  // when neither activation is present so user-activated calls do not activate
  // the field trial prematurely.
  const bool has_valid_user_activation =
      web_frame->HasTransientUserActivation() ||
      (std::exchange(has_unconsumed_popup_activation_, false) &&
       IsSameSiteWithOpener(web_frame)) ||
      !password_manager::features::
          RemoteActorCredentialSharingRequireUserActivationEnabled();
  if (!has_valid_user_activation) {
    base::BindOnce(
        &RemoteActorCredentialSharingExtension::RunCompletionCallback,
        weak_ptr_factory_.GetWeakPtr(), std::move(global_callback),
        /*success=*/false)
        .Run();
    return;
  }

  GetRemoteInterface().RequestAgentAuthentication(
      gaia_id, domain, task_id, std::move(options),
      base::BindOnce(
          &RemoteActorCredentialSharingExtension::RunCompletionCallback,
          weak_ptr_factory_.GetWeakPtr(), std::move(global_callback)));
}

void RemoteActorCredentialSharingExtension::RunCompletionCallback(
    std::unique_ptr<v8::Global<v8::Function>> callback,
    bool success) {
  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  v8::Isolate* isolate = web_frame->GetAgentGroupScheduler()->Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = web_frame->MainWorldScriptContext();
  if (context.IsEmpty()) {
    return;
  }

  v8::Local<v8::Function> callback_local =
      v8::Local<v8::Function>::New(isolate, *callback);
  if (callback_local.IsEmpty()) {
    return;
  }

  // Security hardening: Verify the callback's creation context is still the
  // current main world script context before executing it. This prevents
  // context leakage (UXSS) or crashes if navigation occurred.
  v8::Local<v8::Context> callback_context;
  if (!callback_local->GetCreationContext(isolate).ToLocal(&callback_context) ||
      callback_context != context) {
    return;
  }

  v8::Context::Scope context_scope(context);

  v8::Local<v8::Value> argv[] = {v8::Boolean::New(isolate, success)};
  web_frame->CallFunctionEvenIfScriptDisabled(
      callback_local, v8::Undefined(isolate), std::size(argv), argv);
}

chrome::mojom::RemoteActorCredentialSharing&
RemoteActorCredentialSharingExtension::GetRemoteInterface() {
  if (!remote_interface_.is_bound()) {
    render_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
        remote_interface_.BindNewEndpointAndPassReceiver());
  }
  return *remote_interface_.get();
}
