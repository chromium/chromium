// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/google_accounts_private_api_extension.h"

#include <tuple>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/renderer/google_accounts_private_api_util.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/renderer/render_frame.h"
#include "gin/arguments.h"
#include "gin/converter.h"
#include "gin/function_template.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"

// static
void GoogleAccountsPrivateApiExtension::Create(content::RenderFrame* frame) {
  new GoogleAccountsPrivateApiExtension(frame);
}

GoogleAccountsPrivateApiExtension::GoogleAccountsPrivateApiExtension(
    content::RenderFrame* frame)
    : content::RenderFrameObserver(frame) {}

GoogleAccountsPrivateApiExtension::~GoogleAccountsPrivateApiExtension() =
    default;

void GoogleAccountsPrivateApiExtension::OnDestruct() {
  delete this;
}

void GoogleAccountsPrivateApiExtension::DidCreateScriptContext(
    v8::Local<v8::Context> v8_context,
    int32_t world_id) {
  if (!render_frame() || world_id != content::ISOLATED_WORLD_ID_GLOBAL) {
    return;
  }

  if (ShouldExposeGoogleAccountsJavascriptApi(render_frame())) {
    InjectScript();
  }
}

void GoogleAccountsPrivateApiExtension::InjectScript() {
  DCHECK(render_frame());

  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  v8::Isolate* isolate = web_frame->GetAgentGroupScheduler()->Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = web_frame->MainWorldScriptContext();
  if (context.IsEmpty()) {
    return;
  }

  v8::Context::Scope context_scope(context);

  // This runs from RenderFrameObserver::DidCreateScriptContext(), while the
  // frame's window proxy is still being initialized. Author script must not
  // run here: ordinary [[Get]]/[[Set]] operations could otherwise invoke
  // page-defined accessors or traps synchronously, which can detach the frame
  // and destroy `this` while `InjectScript()` is still on the stack
  // (use-after-free). Disallow JS execution, construct a fresh OAuthConsent
  // object unreachable by page script, and install it directly on the global
  // object via CreateDataProperty() without CHECK-crashing on failure.
  v8::Isolate::DisallowJavascriptExecutionScope no_script(
      isolate, v8::Isolate::DisallowJavascriptExecutionScope::THROW_ON_FAILURE);
  v8::TryCatch try_catch(isolate);

  v8::Local<v8::Function> function;
  if (!gin::CreateFunctionTemplate(
           isolate, base::BindRepeating(
                        &GoogleAccountsPrivateApiExtension::SetConsentResult,
                        weak_ptr_factory_.GetWeakPtr()))
           ->GetFunction(context)
           .ToLocal(&function)) {
    return;
  }

  v8::Local<v8::Object> oauth_consent = v8::Object::New(isolate);
  if (!oauth_consent
           ->CreateDataProperty(
               context, gin::StringToSymbol(isolate, "setConsentResult"),
               function)
           .FromMaybe(false)) {
    return;
  }

  std::ignore = context->Global()->CreateDataProperty(
      context, gin::StringToSymbol(isolate, "OAuthConsent"), oauth_consent);
}

void GoogleAccountsPrivateApiExtension::SetConsentResult(gin::Arguments* args) {
  std::string consent_result;
  if (!args->GetNext(&consent_result)) {
    DLOG(ERROR) << "No consent result";
    args->ThrowError();
    return;
  }

  if (!remote_.is_bound()) {
    render_frame()->GetRemoteAssociatedInterfaces()->GetInterface(&remote_);
  }

  remote_->SetConsentResult(consent_result);
}
