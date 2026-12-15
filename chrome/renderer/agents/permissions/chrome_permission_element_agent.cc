// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/agents/permissions/chrome_permission_element_agent.h"

#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "content/public/renderer/render_frame.h"
#include "extensions/common/constants.h"
#include "gin/converter.h"
#include "gin/function_template.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-script.h"

namespace agents {

namespace {

// Defines an empty <chrome-agent-permission> custom element inside a private
// closure receiving native C++ bridge functions so no internal hooks leak onto
// window. Embeds the browser-owned WebUI via SurfaceEmbed (<embed>) inside a
// closed shadow root.
constexpr char kInstallChromePermissionElementScript[] = R"JS(
((createPrompt, destroyPrompt) => {
  if (typeof customElements === 'undefined' ||
      customElements.get('chrome-agent-permission')) {
    return;
  }

  // Capture DOM intrinsics eagerly before page script runs so prototype
  // tampering cannot intercept element or shadow-DOM creation.
  const call = Function.prototype.bind.bind(Function.prototype.call);
  const createElement = call(Document.prototype.createElement);
  const attachShadow = call(Element.prototype.attachShadow);
  const setAttribute = call(Element.prototype.setAttribute);
  const appendChild = call(Node.prototype.appendChild);
  const removeChild = call(Node.prototype.removeChild);
  const getIsConnected = call(
      Object.getOwnPropertyDescriptor(Node.prototype, 'isConnected').get);
  const setAdoptedStyleSheets = call(
      Object.getOwnPropertyDescriptor(
          ShadowRoot.prototype, 'adoptedStyleSheets').set);

  // Use a constructed stylesheet instead of an inline <style> element so
  // strict `style-src 'self'` CSPs do not block shadow-DOM styling.
  // Note: :host min-width/min-height are layout defaults only and can be
  // overridden by light-DOM CSS; visibility/size enforcement must happen
  // outside the page's light DOM.
  const sheet = new CSSStyleSheet();
  sheet.replaceSync(
      ':host { display: inline-block; min-width: 200px; ' +
      'min-height: 60px; box-sizing: border-box; }' +
      'embed { border: none; width: 100%; height: 100%; ' +
      'display: block; }');

  class ChromePermissionElement extends HTMLElement {
    #shadow = null;
    #embed = null;
    #contentId = null;
    #requesting = false;

    constructor() {
      super();

      this.#shadow = attachShadow(this, {mode: 'closed'});
      setAdoptedStyleSheets(this.#shadow, [sheet]);
    }

    connectedCallback() {
      if (this.#contentId || this.#requesting) {
        return;
      }
      this.#requesting = true;
      createPrompt((contentId) => {
        this.#requesting = false;
        if (!contentId) {
          return;
        }
        if (!getIsConnected(this)) {
          destroyPrompt(contentId);
          return;
        }
        this.#contentId = contentId;
        const embed = createElement(document, 'embed');
        setAttribute(embed, 'type', 'application/x-chromium-surface-embed');
        setAttribute(embed, 'data-content-id', contentId);
        this.#embed = embed;
        appendChild(this.#shadow, embed);
      });
    }

    // Preserve the embedded prompt WebContents across atomic moveBefore()
    // reparenting instead of tearing it down and recreating it.
    connectedMoveCallback() {}

    disconnectedCallback() {
      if (this.#embed && this.#shadow) {
        removeChild(this.#shadow, this.#embed);
        this.#embed = null;
      }
      if (this.#contentId) {
        const id = this.#contentId;
        this.#contentId = null;
        destroyPrompt(id);
      }
    }
  }

  customElements.define('chrome-agent-permission', ChromePermissionElement);
})
)JS";

}  // namespace

ChromePermissionElementAgent::ChromePermissionElementAgent(
    content::RenderFrame* render_frame)
    : content::RenderFrameObserver(render_frame) {}

ChromePermissionElementAgent::~ChromePermissionElementAgent() = default;

void ChromePermissionElementAgent::DidCreateScriptContext(
    v8::Local<v8::Context> context,
    int32_t world_id) {
  // Only inject into the main world of top-level chrome-extension:// frames.
  if (world_id != 0) {
    return;
  }

  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  if (!web_frame->IsOutermostMainFrame()) {
    return;
  }

  blink::WebSecurityOrigin origin = web_frame->GetSecurityOrigin();
  if (origin.IsOpaque() || origin.Protocol() != extensions::kExtensionScheme) {
    return;
  }

  v8::Isolate* isolate = web_frame->GetAgentGroupScheduler()->Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Context::Scope context_scope(context);
  v8::TryCatch try_catch(isolate);

  v8::Local<v8::String> source;
  if (!v8::String::NewFromUtf8(isolate, kInstallChromePermissionElementScript,
                               v8::NewStringType::kNormal)
           .ToLocal(&source)) {
    return;
  }

  v8::Local<v8::Script> script;
  if (!v8::Script::Compile(context, source).ToLocal(&script)) {
    return;
  }

  v8::Local<v8::Value> installer_val;
  if (!script->Run(context).ToLocal(&installer_val) ||
      !installer_val->IsFunction()) {
    return;
  }

  v8::Local<v8::Function> create_prompt_fn;
  v8::Local<v8::Function> destroy_prompt_fn;
  if (!gin::CreateFunctionTemplate(
           isolate, base::BindRepeating(
                        &ChromePermissionElementAgent::HandleCreatePrompt,
                        weak_factory_.GetWeakPtr()))
           ->GetFunction(context)
           .ToLocal(&create_prompt_fn) ||
      !gin::CreateFunctionTemplate(
           isolate, base::BindRepeating(
                        &ChromePermissionElementAgent::HandleDestroyPrompt,
                        weak_factory_.GetWeakPtr()))
           ->GetFunction(context)
           .ToLocal(&destroy_prompt_fn)) {
    return;
  }

  v8::Local<v8::Value> argv[] = {create_prompt_fn, destroy_prompt_fn};
  std::ignore = installer_val.As<v8::Function>()->Call(
      context, context->Global(), std::size(argv), argv);
}

void ChromePermissionElementAgent::WillReleaseScriptContext(
    v8::Local<v8::Context> context,
    int32_t world_id) {
  if (world_id == 0) {
    weak_factory_.InvalidateWeakPtrs();
    host_.reset();
  }
}

void ChromePermissionElementAgent::OnDestruct() {
  delete this;
}

void ChromePermissionElementAgent::HandleCreatePrompt(
    v8::Local<v8::Function> callback) {
  v8::Isolate* isolate =
      render_frame()->GetWebFrame()->GetAgentGroupScheduler()->Isolate();
  v8::Global<v8::Function> global_callback(isolate, callback);
  EnsureHostBound();
  host_->CreatePrompt(
      base::BindOnce(&ChromePermissionElementAgent::OnPromptCreated,
                     weak_factory_.GetWeakPtr(), std::move(global_callback)));
}

void ChromePermissionElementAgent::OnPromptCreated(
    v8::Global<v8::Function> global_callback,
    const std::optional<base::UnguessableToken>& content_id) {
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
  v8::Context::Scope context_scope(context);
  v8::TryCatch try_catch(isolate);
  v8::Local<v8::Value> arg =
      content_id.has_value() ? gin::StringToV8(isolate, content_id->ToString())
                             : v8::Null(isolate).As<v8::Value>();
  std::ignore = web_frame->CallFunctionEvenIfScriptDisabled(
      global_callback.Get(isolate), v8::Undefined(isolate), 1, &arg);
}

void ChromePermissionElementAgent::HandleDestroyPrompt(
    const std::string& content_id) {
  std::optional<base::UnguessableToken> token =
      base::UnguessableToken::DeserializeFromString(content_id);
  if (!token.has_value()) {
    return;
  }
  EnsureHostBound();
  host_->DestroyPrompt(*token);
}

void ChromePermissionElementAgent::EnsureHostBound() {
  if (host_.is_bound()) {
    return;
  }
  render_frame()->GetBrowserInterfaceBroker().GetInterface(
      host_.BindNewPipeAndPassReceiver());
}

}  // namespace agents
