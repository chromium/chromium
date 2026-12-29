// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/password_manager/remote_actor_credential_sharing_extension.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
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
#include "third_party/blink/public/common/frame/user_activation_update_scope.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/web/web_document_loader.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "url/origin.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-promise.h"

namespace {

constinit std::optional<bool> g_is_locked_to_site_override;

bool IsProcessLockedToSite() {
  return g_is_locked_to_site_override.has_value()
             ? *g_is_locked_to_site_override
             : blink::Platform::Current()->IsLockedToSite();
}

bool ShouldExposeRemoteActorCredentialSharingJavascriptApi(
    content::RenderFrame* render_frame) {
  if (!render_frame || render_frame->IsInFencedFrameTree()) {
    return false;
  }

  blink::WebLocalFrame* web_frame = render_frame->GetWebFrame();
  CHECK(web_frame);

  // Site isolation verification: Ensure the frame is locked to its site.
  if (!IsProcessLockedToSite()) {
    return false;
  }

  // Verify that the frame's security origin is allowed.
  const url::Origin origin = url::Origin(web_frame->GetSecurityOrigin());
  if (render_frame->IsMainFrame()) {
    return password_manager::IsRemoteActorCredentialSharingAllowedForOrigin(
        origin);
  }

  if (!password_manager::features::
          RemoteActorCredentialSharingSearchIframeEnabled()) {
    return false;
  }

  // Only allow direct child iframes (never nested grandchildren) embedded in
  // allowlisted Search embedder origins. In an OOPIF, `Parent()` / `Top()` will
  // be a `blink::WebRemoteFrame`, so never cast them to `WebLocalFrame`.
  blink::WebFrame* parent = web_frame->Parent();
  if (!parent || parent != web_frame->Top()) {
    return false;
  }
  return password_manager::IsAllowedSearchSubframeOriginPair(
      origin, url::Origin(parent->GetSecurityOrigin()));
}

bool IsSameSiteWithOpener(blink::WebLocalFrame* web_frame) {
  if (!web_frame || !web_frame->Opener()) {
    return false;
  }
  return net::SchemefulSite::IsSameSite(
      url::Origin(web_frame->GetSecurityOrigin()),
      url::Origin(web_frame->Opener()->GetSecurityOrigin()));
}

v8::Local<v8::Object> CreateSaveAgentPasswordResultObject(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    chrome::mojom::SaveAgentPasswordResult result) {
  CHECK(password_manager::features::
            RemoteActorCredentialSharingSaveNewCredentialEnabled());
  v8::Local<v8::Object> obj = v8::Object::New(isolate);
  bool success = false;
  std::optional<std::string_view> failure_reason;
  switch (result) {
    case chrome::mojom::SaveAgentPasswordResult::kSuccess:
      success = true;
      break;
    case chrome::mojom::SaveAgentPasswordResult::kNotSignedIn:
      failure_reason = "not_signed_in";
      break;
    case chrome::mojom::SaveAgentPasswordResult::kVaultLocked:
      failure_reason = "vault_locked";
      break;
    case chrome::mojom::SaveAgentPasswordResult::kSaveFailed:
      failure_reason = "save_failed";
      break;
  }
  std::ignore =
      obj->CreateDataProperty(context, gin::StringToV8(isolate, "success"),
                              v8::Boolean::New(isolate, success));
  if (failure_reason.has_value()) {
    std::ignore = obj->CreateDataProperty(
        context, gin::StringToV8(isolate, "failureReason"),
        gin::StringToV8(isolate, *failure_reason));
  }
  return obj;
}

v8::Local<v8::Object> CreateAuthResultObject(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    chrome::mojom::RequestAgentAuthenticationResult result) {
  using Result = chrome::mojom::RequestAgentAuthenticationResult;
  std::string_view status = "FAILED";
  std::optional<std::string_view> reason;
  switch (result) {
    case Result::kSuccess:
      status = "SUCCESS";
      break;
    case Result::kCancelled:
      status = "CANCELLED";
      break;
    case Result::kFailed:
      // Intentionally leave `reason` unset for generic/opaque failures.
      break;
    case Result::kNoPassword:
      reason = "NO_PASSWORD";
      break;
    case Result::kAccountMismatch:
      reason = "ACCOUNT_MISMATCH";
      break;
    case Result::kUploadFailed:
      reason = "UPLOAD_FAILED";
      break;
  }

  v8::Local<v8::Object> obj = v8::Object::New(isolate);
  std::ignore =
      obj->CreateDataProperty(context, gin::StringToV8(isolate, "status"),
                              gin::StringToV8(isolate, status));
  if (reason.has_value()) {
    std::ignore =
        obj->CreateDataProperty(context, gin::StringToV8(isolate, "reason"),
                                gin::StringToV8(isolate, *reason));
  }
  return obj;
}

void RejectWithTypeError(v8::Isolate* isolate,
                         v8::Local<v8::Context> context,
                         v8::Local<v8::Promise::Resolver> resolver,
                         std::string_view message) {
  std::ignore = resolver->Reject(
      context, v8::Exception::TypeError(gin::StringToV8(isolate, message)));
}

// Extracts `key` from `options_obj` under a `TryCatch` so a hostile JS getter
// or `Proxy` trap rejects `resolver` cleanly instead of leaving an uncaught
// exception.
bool GetOptionProperty(v8::Isolate* isolate,
                       v8::Local<v8::Context> context,
                       v8::Local<v8::Object> options_obj,
                       v8::Local<v8::Promise::Resolver> resolver,
                       std::string_view key,
                       v8::Local<v8::Value>& out) {
  v8::TryCatch try_catch(isolate);
  if (!options_obj->Get(context, gin::StringToV8(isolate, key)).ToLocal(&out) ||
      try_catch.HasCaught()) {
    if (try_catch.CanContinue()) {
      v8::Local<v8::Value> exception =
          try_catch.HasCaught() ? try_catch.Exception()
                                : v8::Exception::TypeError(gin::StringToV8(
                                      isolate, "Failed to read options."));
      try_catch.Reset();
      std::ignore = resolver->Reject(context, exception);
    }
    return false;
  }
  return true;
}

// Parses and validates `options` passed to `requestAgentManualAuthentication`.
// On failure, rejects `resolver` with the caught JS exception or a TypeError
// and returns nullptr.
chrome::mojom::RequestAgentManualAuthenticationOptionsPtr
ParseManualAuthenticationOptions(v8::Isolate* isolate,
                                 v8::Local<v8::Context> context,
                                 gin::Arguments* args,
                                 v8::Local<v8::Promise::Resolver> resolver) {
  if (args->Length() != 1) {
    RejectWithTypeError(isolate, context, resolver,
                        "Invalid number of arguments.");
    return nullptr;
  }

  v8::Local<v8::Object> options_obj;
  if (!args->GetNext(&options_obj) || options_obj->IsArray() ||
      options_obj->IsFunction()) {
    RejectWithTypeError(isolate, context, resolver,
                        "options must be an object.");
    return nullptr;
  }

  v8::Local<v8::Value> gaia_id_val;
  v8::Local<v8::Value> domain_val;
  v8::Local<v8::Value> task_id_val;
  v8::Local<v8::Value> default_save_to_gpm_val;
  if (!GetOptionProperty(isolate, context, options_obj, resolver, "gaiaId",
                         gaia_id_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver, "domain",
                         domain_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver, "taskId",
                         task_id_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver,
                         "defaultSaveToGpm", default_save_to_gpm_val)) {
    return nullptr;
  }

  std::string gaia_id;
  std::string domain;
  std::string task_id;
  if (!gin::ConvertFromV8(isolate, gaia_id_val, &gaia_id) ||
      !gin::ConvertFromV8(isolate, domain_val, &domain) ||
      !gin::ConvertFromV8(isolate, task_id_val, &task_id)) {
    RejectWithTypeError(isolate, context, resolver,
                        "gaiaId, domain, and taskId must be strings.");
    return nullptr;
  }

  bool default_save_to_gpm = false;
  if (!default_save_to_gpm_val->IsUndefined()) {
    if (!default_save_to_gpm_val->IsBoolean()) {
      RejectWithTypeError(isolate, context, resolver,
                          "options.defaultSaveToGpm must be a boolean.");
      return nullptr;
    }
    default_save_to_gpm = default_save_to_gpm_val.As<v8::Boolean>()->Value();
  }

  if (!password_manager::AreManualAuthenticationArgumentsValid(gaia_id, domain,
                                                               task_id)) {
    RejectWithTypeError(isolate, context, resolver, "Invalid argument value.");
    return nullptr;
  }

  return chrome::mojom::RequestAgentManualAuthenticationOptions::New(
      std::move(gaia_id), std::move(domain), std::move(task_id),
      default_save_to_gpm);
}
}  // namespace

// static
void RemoteActorCredentialSharingExtension::MaybeCreate(
    content::RenderFrame* render_frame) {
  if (password_manager::features::RemoteActorCredentialSharingEnabled() &&
      (render_frame->IsMainFrame() ||
       password_manager::features::
           RemoteActorCredentialSharingSearchIframeEnabled())) {
    new RemoteActorCredentialSharingExtension(render_frame);
  }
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
      render_frame()->IsMainFrame() && IsSameSiteWithOpener(web_frame) &&
      document_loader &&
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

  const std::optional<password_manager::RemoteActorType> actor_type =
      password_manager::GetRemoteActorTypeForOrigin(
          url::Origin(render_frame()->GetWebFrame()->GetSecurityOrigin()));

  // Keep `saveAgentPassword` main-frame and Gemini-only.
  if (render_frame()->IsMainFrame() &&
      actor_type == password_manager::RemoteActorType::kGemini &&
      password_manager::features::
          RemoteActorCredentialSharingSaveNewCredentialEnabled()) {
    std::ignore = chrome->Set(
        context, gin::StringToV8(isolate, "saveAgentPassword"),
        gin::CreateFunctionTemplate(
            isolate,
            base::BindRepeating(
                &RemoteActorCredentialSharingExtension::SaveAgentPassword,
                weak_ptr_factory_.GetWeakPtr()))
            ->GetFunction(context)
            .ToLocalChecked());
  }

  if (actor_type.has_value() &&
      password_manager::IsRemoteActorManualAuthenticationEnabledForActor(
          *actor_type)) {
    std::ignore = chrome->Set(
        context, gin::StringToV8(isolate, "requestAgentManualAuthentication"),
        gin::CreateFunctionTemplate(
            isolate,
            base::BindRepeating(&RemoteActorCredentialSharingExtension::
                                    RequestAgentManualAuthentication,
                                weak_ptr_factory_.GetWeakPtr()))
            ->GetFunction(context)
            .ToLocalChecked());
  }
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

  // Main frames require a transient user gesture, a one-time fallback for a
  // same-site opener popup, or
  // `kRemoteActorCredentialSharingRequireUserActivation` disabled. Subframes
  // strictly require transient user activation (without consuming it, matching
  // main-frame `requestAgentAuthentication()`, with no popup fallback and no
  // feature-flag opt-out).
  const bool has_valid_user_activation =
      render_frame()->IsMainFrame()
          ? (web_frame->HasTransientUserActivation() ||
             (std::exchange(has_unconsumed_popup_activation_, false) &&
              IsSameSiteWithOpener(web_frame)) ||
             !password_manager::features::
                 RemoteActorCredentialSharingRequireUserActivationEnabled())
          : web_frame->HasTransientUserActivation();
  if (!has_valid_user_activation) {
    base::BindOnce(
        &RemoteActorCredentialSharingExtension::RunCompletionCallback,
        weak_ptr_factory_.GetWeakPtr(), std::move(global_callback),
        chrome::mojom::RequestAgentAuthenticationResult::kFailed)
        .Run();
    return;
  }

  GetRemoteInterface().RequestAgentAuthentication(
      gaia_id, domain, task_id, std::move(options),
      base::BindOnce(
          &RemoteActorCredentialSharingExtension::RunCompletionCallback,
          weak_ptr_factory_.GetWeakPtr(), std::move(global_callback)));
}

void RemoteActorCredentialSharingExtension::SaveAgentPassword(
    gin::Arguments* args) {
  CHECK(password_manager::features::
            RemoteActorCredentialSharingSaveNewCredentialEnabled());
  v8::Isolate* isolate = args->isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = isolate->GetCurrentContext();
  if (context.IsEmpty()) {
    return;
  }

  v8::Local<v8::Promise::Resolver> resolver;
  if (!v8::Promise::Resolver::New(context).ToLocal(&resolver)) {
    return;
  }
  args->Return(resolver->GetPromise().As<v8::Value>());

  blink::WebLocalFrame* web_frame =
      render_frame() ? render_frame()->GetWebFrame() : nullptr;
  if (!web_frame || context != web_frame->MainWorldScriptContext()) {
    RejectWithTypeError(isolate, context, resolver,
                        "Invalid execution context.");
    return;
  }
  CHECK(password_manager::GetRemoteActorTypeForOrigin(
            url::Origin(web_frame->GetSecurityOrigin())) ==
        password_manager::RemoteActorType::kGemini);

  // Validate all arguments before consuming transient or popup user activation
  // so malformed calls reject without burning activation.
  if (args->Length() != 1) {
    RejectWithTypeError(isolate, context, resolver,
                        "Invalid number of arguments.");
    return;
  }

  v8::Local<v8::Object> options_obj;
  if (!args->GetNext(&options_obj) || options_obj->IsArray() ||
      options_obj->IsFunction()) {
    RejectWithTypeError(isolate, context, resolver,
                        "options must be an object.");
    return;
  }

  // Extract all `options` properties under a `TryCatch` and re-verify
  // extension/frame/context liveness afterward in case a getter synchronously
  // detached or navigated the frame.
  base::WeakPtr<RemoteActorCredentialSharingExtension> weak_self =
      weak_ptr_factory_.GetWeakPtr();

  v8::Local<v8::Value> gaia_id_val;
  v8::Local<v8::Value> domain_val;
  v8::Local<v8::Value> username_val;
  v8::Local<v8::Value> password_val;
  v8::Local<v8::Value> save_to_passbox_val;
  v8::Local<v8::Value> save_to_gpm_val;
  v8::Local<v8::Value> task_id_val;
  if (!GetOptionProperty(isolate, context, options_obj, resolver, "gaiaId",
                         gaia_id_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver, "domain",
                         domain_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver, "username",
                         username_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver, "password",
                         password_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver,
                         "saveToPassbox", save_to_passbox_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver, "saveToGpm",
                         save_to_gpm_val) ||
      !GetOptionProperty(isolate, context, options_obj, resolver, "taskId",
                         task_id_val)) {
    return;
  }

  if (!weak_self || !render_frame()) {
    RejectWithTypeError(isolate, context, resolver,
                        "Invalid execution context.");
    return;
  }
  web_frame = render_frame()->GetWebFrame();
  if (!web_frame || web_frame->MainWorldScriptContext() != context) {
    RejectWithTypeError(isolate, context, resolver,
                        "Invalid execution context.");
    return;
  }

  std::string gaia_id;
  std::string domain;
  std::u16string username;
  std::u16string password;
  if (!gin::ConvertFromV8(isolate, gaia_id_val, &gaia_id) ||
      !gin::ConvertFromV8(isolate, domain_val, &domain) ||
      !gin::ConvertFromV8(isolate, username_val, &username) ||
      !gin::ConvertFromV8(isolate, password_val, &password)) {
    RejectWithTypeError(
        isolate, context, resolver,
        "gaiaId, domain, username, and password must be strings.");
    return;
  }

  bool save_to_passbox = false;
  if (!save_to_passbox_val->IsUndefined()) {
    if (!save_to_passbox_val->IsBoolean()) {
      RejectWithTypeError(isolate, context, resolver,
                          "options.saveToPassbox must be a boolean.");
      return;
    }
    save_to_passbox = save_to_passbox_val.As<v8::Boolean>()->Value();
  }

  bool save_to_gpm = true;
  if (!save_to_gpm_val->IsUndefined()) {
    if (!save_to_gpm_val->IsBoolean()) {
      RejectWithTypeError(isolate, context, resolver,
                          "options.saveToGpm must be a boolean.");
      return;
    }
    save_to_gpm = save_to_gpm_val.As<v8::Boolean>()->Value();
  }

  if (!save_to_passbox && !save_to_gpm) {
    RejectWithTypeError(
        isolate, context, resolver,
        "At least one of options.saveToPassbox or options.saveToGpm must be "
        "true.");
    return;
  }

  std::optional<std::string> task_id;
  if (!task_id_val->IsUndefined()) {
    std::string parsed_task_id;
    if (!gin::ConvertFromV8(isolate, task_id_val, &parsed_task_id)) {
      RejectWithTypeError(isolate, context, resolver,
                          "options.taskId must be a string.");
      return;
    }
    task_id = std::move(parsed_task_id);
  }

  if (!password_manager::AreSaveAgentPasswordArgumentsValid(
          gaia_id, domain, username, password, save_to_passbox, save_to_gpm,
          task_id)) {
    RejectWithTypeError(isolate, context, resolver, "Invalid argument value.");
    return;
  }

  if (!ConsumeValidUserActivation(
          web_frame,
          &password_manager::features::
              RemoteActorCredentialSharingRequireUserActivationEnabled)) {
    std::ignore = resolver->Resolve(
        context, CreateSaveAgentPasswordResultObject(
                     isolate, context,
                     chrome::mojom::SaveAgentPasswordResult::kSaveFailed));
    return;
  }

  auto mojo_options = chrome::mojom::SaveAgentPasswordOptions::New(
      std::move(gaia_id), std::move(domain), std::move(username),
      std::move(password), save_to_passbox, save_to_gpm,
      save_to_passbox ? std::move(task_id) : std::nullopt);
  auto global_resolver =
      std::make_unique<v8::Global<v8::Promise::Resolver>>(isolate, resolver);
  GetRemoteInterface().SaveAgentPassword(
      std::move(mojo_options),
      base::BindOnce(
          &RemoteActorCredentialSharingExtension::OnSaveAgentPasswordCompleted,
          weak_ptr_factory_.GetWeakPtr(), std::move(global_resolver)));
}

void RemoteActorCredentialSharingExtension::RequestAgentManualAuthentication(
    gin::Arguments* args) {
  v8::Isolate* isolate = args->isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = isolate->GetCurrentContext();
  if (context.IsEmpty()) {
    return;
  }

  v8::Local<v8::Promise::Resolver> resolver;
  if (!v8::Promise::Resolver::New(context).ToLocal(&resolver)) {
    return;
  }
  args->Return(resolver->GetPromise().As<v8::Value>());

  base::WeakPtr<RemoteActorCredentialSharingExtension> weak_self =
      weak_ptr_factory_.GetWeakPtr();
  chrome::mojom::RequestAgentManualAuthenticationOptionsPtr mojo_options =
      ParseManualAuthenticationOptions(isolate, context, args, resolver);
  if (!mojo_options) {
    return;
  }

  // Verify extension, frame, and context liveness after parsing (which may
  // invoke JS getters that detach or navigate the frame).
  blink::WebLocalFrame* web_frame =
      (weak_self && render_frame()) ? render_frame()->GetWebFrame() : nullptr;
  if (!web_frame || web_frame->MainWorldScriptContext() != context) {
    RejectWithTypeError(isolate, context, resolver,
                        "Invalid execution context.");
    return;
  }

  const std::optional<password_manager::RemoteActorType> actor_type =
      password_manager::GetRemoteActorTypeForOrigin(
          url::Origin(web_frame->GetSecurityOrigin()));
  CHECK(actor_type.has_value() &&
        password_manager::IsRemoteActorManualAuthenticationEnabledForActor(
            *actor_type));

  if (!ConsumeValidUserActivation(
          web_frame,
          &password_manager::features::
              RemoteActorManualAuthenticationRequireUserActivationEnabled)) {
    std::ignore = resolver->Resolve(
        context, CreateAuthResultObject(
                     isolate, context,
                     chrome::mojom::RequestAgentAuthenticationResult::kFailed));
    return;
  }

  auto global_resolver =
      std::make_unique<v8::Global<v8::Promise::Resolver>>(isolate, resolver);
  GetRemoteInterface().RequestAgentManualAuthentication(
      std::move(mojo_options),
      base::BindOnce(&RemoteActorCredentialSharingExtension::
                         OnRequestAgentManualAuthenticationCompleted,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(global_resolver)));
}

bool RemoteActorCredentialSharingExtension::ConsumeValidUserActivation(
    blink::WebLocalFrame* web_frame,
    base::FunctionRef<bool()> is_activation_required) {
  // Consume a transient user gesture scoped to this renderer so the
  // browser-side `ConsumeTransientUserActivation()` does not race with Blink's
  // IPC update.
  if (web_frame->ConsumeTransientUserActivation(
          blink::UserActivationUpdateScope::kCurrentRenderer)) {
    return true;
  }
  // Subframes strictly require transient user activation (no popup fallback and
  // no `is_activation_required` bypass).
  if (!render_frame()->IsMainFrame()) {
    return false;
  }
  // For main frames, allow the one-time fallback for a same-site opener popup,
  // and query `is_activation_required` only when neither activation is present
  // so user-activated calls do not activate the field trial prematurely.
  return (std::exchange(has_unconsumed_popup_activation_, false) &&
          IsSameSiteWithOpener(web_frame)) ||
         !is_activation_required();
}

void RemoteActorCredentialSharingExtension::RunCompletionCallback(
    std::unique_ptr<v8::Global<v8::Function>> callback,
    chrome::mojom::RequestAgentAuthenticationResult result) {
  if (!render_frame()) {
    return;
  }
  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  if (!web_frame) {
    return;
  }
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

  const bool success =
      result == chrome::mojom::RequestAgentAuthenticationResult::kSuccess;
  if (password_manager::features::
          RemoteActorCredentialSharingErrorDetailsEnabled()) {
    v8::Local<v8::Value> argv[] = {
        v8::Boolean::New(isolate, success),
        CreateAuthResultObject(isolate, context, result),
    };
    web_frame->CallFunctionEvenIfScriptDisabled(
        callback_local, v8::Undefined(isolate), std::size(argv), argv);
    return;
  }

  v8::Local<v8::Value> argv[] = {v8::Boolean::New(isolate, success)};
  web_frame->CallFunctionEvenIfScriptDisabled(
      callback_local, v8::Undefined(isolate), std::size(argv), argv);
}

void RemoteActorCredentialSharingExtension::ResolvePromiseInMainWorld(
    std::unique_ptr<v8::Global<v8::Promise::Resolver>> resolver,
    base::FunctionRef<v8::Local<v8::Value>(v8::Isolate*,
                                           v8::Local<v8::Context>)>
        create_result) {
  if (!render_frame()) {
    return;
  }
  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  if (!web_frame) {
    return;
  }
  v8::Isolate* isolate = web_frame->GetAgentGroupScheduler()->Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = web_frame->MainWorldScriptContext();
  if (context.IsEmpty()) {
    return;
  }

  v8::Local<v8::Promise::Resolver> resolver_local =
      v8::Local<v8::Promise::Resolver>::New(isolate, *resolver);
  if (resolver_local.IsEmpty()) {
    return;
  }

  // Security hardening: Verify the resolver's creation context is still the
  // current main world script context before resolving it. This prevents
  // context leakage (UXSS) or crashes if navigation occurred.
  v8::Local<v8::Context> creation_context;
  if (!resolver_local->GetCreationContext(isolate).ToLocal(&creation_context) ||
      creation_context != context) {
    return;
  }

  v8::Context::Scope context_scope(context);
  v8::MicrotasksScope microtasks_scope(context,
                                       v8::MicrotasksScope::kRunMicrotasks);
  std::ignore =
      resolver_local->Resolve(context, create_result(isolate, context));
}

void RemoteActorCredentialSharingExtension::OnSaveAgentPasswordCompleted(
    std::unique_ptr<v8::Global<v8::Promise::Resolver>> resolver,
    chrome::mojom::SaveAgentPasswordResult result) {
  CHECK(password_manager::features::
            RemoteActorCredentialSharingSaveNewCredentialEnabled());
  ResolvePromiseInMainWorld(
      std::move(resolver),
      [result](v8::Isolate* isolate, v8::Local<v8::Context> context) {
        return CreateSaveAgentPasswordResultObject(isolate, context, result);
      });
}

void RemoteActorCredentialSharingExtension::
    OnRequestAgentManualAuthenticationCompleted(
        std::unique_ptr<v8::Global<v8::Promise::Resolver>> resolver,
        chrome::mojom::RequestAgentAuthenticationResult result) {
  ResolvePromiseInMainWorld(
      std::move(resolver),
      [result](v8::Isolate* isolate, v8::Local<v8::Context> context) {
        return CreateAuthResultObject(isolate, context, result);
      });
}

chrome::mojom::RemoteActorCredentialSharing&
RemoteActorCredentialSharingExtension::GetRemoteInterface() {
  if (!remote_interface_.is_bound()) {
    render_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
        remote_interface_.BindNewEndpointAndPassReceiver());
  }
  return *remote_interface_.get();
}
