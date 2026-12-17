// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/agents/permissions/chrome_permission_element_agent.h"

#include <stdint.h>

#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/unguessable_token.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "content/public/renderer/render_frame.h"
#include "extensions/common/constants.h"
#include "gin/converter.h"
#include "gin/function_template.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-persistent-handle.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-script.h"

namespace agents {

namespace {

// Defines the <chrome-agent-permission> custom element inside a private closure
// receiving native C++ bridge functions so no internal hooks leak onto window.
constexpr char kInstallChromePermissionElementScript[] = R"JS(
((createPrompt, destroyPrompt, updateRequest, registerCallbacks) => {
  if (typeof customElements === 'undefined' ||
      customElements.get('chrome-agent-permission')) {
    return;
  }

  // Capture DOM intrinsics eagerly before page script runs so prototype
  // tampering cannot intercept element or shadow-DOM creation.
  const call = Function.prototype.bind.bind(Function.prototype.call);
  const createElement = call(Document.prototype.createElement);
  const attachShadow = call(Element.prototype.attachShadow);
  const getAttribute = call(Element.prototype.getAttribute);
  const setAttribute = call(Element.prototype.setAttribute);
  const appendChild = call(Node.prototype.appendChild);
  const removeChild = call(Node.prototype.removeChild);
  const dispatchEvent = call(EventTarget.prototype.dispatchEvent);
  const EventCtor = Event;
  const getStyle = call(
      Object.getOwnPropertyDescriptor(HTMLElement.prototype, 'style').get);
  const setStyleProperty = call(CSSStyleDeclaration.prototype.setProperty);
  const mapGet = call(Map.prototype.get);
  const mapSet = call(Map.prototype.set);
  const mapDelete = call(Map.prototype.delete);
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

  const elementsByContentId = new Map();
  const MAX_INT32 = 0x7fffffff;

  registerCallbacks(
    // Intentionally height-only: the embedder controls element width to avoid
    // width-driven ResizeObserver feedback loops.
    (contentId, _width, height) => {
      const el = mapGet(elementsByContentId, contentId);
      if (el && height > 0) {
        setStyleProperty(getStyle(el), 'height', `${height}px`);
      }
    },
    (contentId, allowed) => {
      const el = mapGet(elementsByContentId, contentId);
      if (el) {
        dispatchEvent(el, new EventCtor(allowed ? 'allow' : 'deny'));
      }
    },
  );

  function splitSpaceTokens(raw) {
    if (!raw || typeof raw !== 'string') {
      return [];
    }
    return raw.trim().split(/\s+/).filter(Boolean);
  }

  function parseTabIds(raw) {
    const out = [];
    for (const token of splitSpaceTokens(raw)) {
      if (/^\d+$/.test(token)) {
        const n = Number(token);
        if (Number.isInteger(n) && n > 0 && n <= MAX_INT32) {
          out.push(n);
        }
      }
    }
    return out;
  }

  function extractTabIdArray(raw) {
    const out = [];
    if (!Array.isArray(raw)) {
      return out;
    }
    for (const id of raw) {
      if (typeof id === 'number' && Number.isInteger(id) &&
          id > 0 && id <= MAX_INT32) {
        out.push(id);
      }
    }
    return out;
  }

  class ChromePermissionElement extends HTMLElement {
    #shadow = null;
    #embed = null;
    #contentId = null;
    #requesting = false;
    #hasJsConfig = false;
    #configConversationId = '';
    #configReadTabs = [];
    #configActuateTabs = [];
    #configOrigins = [];

    static get observedAttributes() {
      return ['conversation-id', 'read-tabs', 'actuate-tabs', 'origins'];
    }

    constructor() {
      super();

      this.#shadow = attachShadow(this, {mode: 'closed'});
      setAdoptedStyleSheets(this.#shadow, [sheet]);
    }

    get conversationId() {
      return getAttribute(this, 'conversation-id') ?? '';
    }
    set conversationId(value) {
      setAttribute(this, 'conversation-id', String(value ?? ''));
    }

    get readTabs() {
      return getAttribute(this, 'read-tabs') ?? '';
    }
    set readTabs(value) {
      setAttribute(this, 'read-tabs', String(value ?? ''));
    }

    get actuateTabs() {
      return getAttribute(this, 'actuate-tabs') ?? '';
    }
    set actuateTabs(value) {
      setAttribute(this, 'actuate-tabs', String(value ?? ''));
    }

    get origins() {
      return getAttribute(this, 'origins') ?? '';
    }
    set origins(value) {
      setAttribute(this, 'origins', String(value ?? ''));
    }

    setConfig(config) {
      const nextConversationId =
          config && typeof config === 'object' &&
                  typeof config.conversationId === 'string' ?
              config.conversationId.trim() : '';
      const nextReadTabs =
          config && typeof config === 'object' ?
              extractTabIdArray(config.readTabs) : [];
      const nextActuateTabs =
          config && typeof config === 'object' ?
              extractTabIdArray(config.actuateTabs) : [];
      const nextOrigins = [];
      if (config && typeof config === 'object' &&
          Array.isArray(config.origins)) {
        for (const origin of config.origins) {
          if (typeof origin === 'string' && origin.trim()) {
            nextOrigins.push(origin.trim());
          }
        }
      }
      this.#hasJsConfig = true;
      this.#configConversationId = nextConversationId;
      this.#configReadTabs = nextReadTabs;
      this.#configActuateTabs = nextActuateTabs;
      this.#configOrigins = nextOrigins;
      if (getIsConnected(this)) {
        this.#syncRequest();
      }
    }

    connectedCallback() {
      if (!this.#contentId && !this.#requesting) {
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
          mapSet(elementsByContentId, contentId, this);
          const embed = createElement(document, 'embed');
          setAttribute(embed, 'type', 'application/x-chromium-surface-embed');
          setAttribute(embed, 'data-content-id', contentId);
          this.#embed = embed;
          appendChild(this.#shadow, embed);
          if (this.#hasJsConfig || this.#hasAnyPermissionAttribute()) {
            this.#syncRequest();
          }
        });
      } else if (this.#contentId) {
        mapSet(elementsByContentId, this.#contentId, this);
        if (this.#hasJsConfig || this.#hasAnyPermissionAttribute()) {
          this.#syncRequest();
        }
      }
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
        mapDelete(elementsByContentId, id);
        destroyPrompt(id);
      }
    }

    attributeChangedCallback(name, oldValue, newValue) {
      if (name === 'conversation-id' || name === 'read-tabs' ||
          name === 'actuate-tabs' || name === 'origins') {
        if (oldValue === newValue && !this.#hasJsConfig) {
          return;
        }
        this.#hasJsConfig = false;
        if (getIsConnected(this)) {
          this.#syncRequest();
        }
      }
    }

    #hasAnyPermissionAttribute() {
      return Boolean(
          getAttribute(this, 'read-tabs') ||
          getAttribute(this, 'actuate-tabs') ||
          getAttribute(this, 'origins'));
    }

    #syncRequest() {
      if (!this.#contentId) {
        return;
      }
      if (this.#hasJsConfig) {
        updateRequest(
            this.#contentId, this.#configConversationId, this.#configReadTabs,
            this.#configActuateTabs, this.#configOrigins);
      } else {
        updateRequest(
            this.#contentId,
            (getAttribute(this, 'conversation-id') || '').trim(),
            parseTabIds(getAttribute(this, 'read-tabs')),
            parseTabIds(getAttribute(this, 'actuate-tabs')),
            splitSpaceTokens(getAttribute(this, 'origins')));
      }
    }
  }

  customElements.define('chrome-agent-permission', ChromePermissionElement);
})
)JS";

}  // namespace

class ChromePermissionElementAgent::PromptBinding
    : public mojom::ChromePermissionClient {
 public:
  // `agent` must be non-null and outlive `this`.
  PromptBinding(
      ChromePermissionElementAgent* agent,
      base::UnguessableToken content_id,
      mojo::PendingRemote<mojom::ChromePermissionPrompt> prompt_remote,
      mojo::PendingReceiver<mojom::ChromePermissionClient> client_receiver)
      : agent_(raw_ref<ChromePermissionElementAgent>::from_ptr(agent)),
        content_id_(std::move(content_id)),
        prompt_remote_(std::move(prompt_remote)),
        pending_client_receiver_(std::move(client_receiver)) {}
  PromptBinding(const PromptBinding&) = delete;
  PromptBinding& operator=(const PromptBinding&) = delete;
  ~PromptBinding() override = default;

  void Activate() {
    if (pending_client_receiver_.is_valid()) {
      client_receiver_.Bind(std::move(pending_client_receiver_));
    }
  }

  void UpdateRequest(mojom::ChromePermissionRequestPtr request) {
    if (prompt_remote_.is_bound()) {
      prompt_remote_->UpdateRequest(std::move(request));
    }
  }

  // mojom::ChromePermissionClient:
  void OnPreferredSizeChanged(const gfx::Size& size) override {
    agent_->DispatchPreferredSize(content_id_, size);
  }

  void OnDecision(bool allowed) override {
    agent_->DispatchDecision(content_id_, allowed);
  }

 private:
  // Owns this `PromptBinding` via `prompts_`, so `agent_` always outlives
  // `this`.
  const raw_ref<ChromePermissionElementAgent> agent_;
  base::UnguessableToken content_id_;
  mojo::Remote<mojom::ChromePermissionPrompt> prompt_remote_;
  mojo::PendingReceiver<mojom::ChromePermissionClient> pending_client_receiver_;
  mojo::Receiver<mojom::ChromePermissionClient> client_receiver_{this};
};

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
  v8::Local<v8::Function> update_request_fn;
  v8::Local<v8::Function> register_callbacks_fn;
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
           .ToLocal(&destroy_prompt_fn) ||
      !gin::CreateFunctionTemplate(
           isolate, base::BindRepeating(
                        &ChromePermissionElementAgent::HandleUpdateRequest,
                        weak_factory_.GetWeakPtr()))
           ->GetFunction(context)
           .ToLocal(&update_request_fn) ||
      !gin::CreateFunctionTemplate(
           isolate, base::BindRepeating(
                        &ChromePermissionElementAgent::HandleRegisterCallbacks,
                        weak_factory_.GetWeakPtr()))
           ->GetFunction(context)
           .ToLocal(&register_callbacks_fn)) {
    return;
  }

  v8::Local<v8::Value> argv[] = {create_prompt_fn, destroy_prompt_fn,
                                 update_request_fn, register_callbacks_fn};
  std::ignore = installer_val.As<v8::Function>()->Call(
      context, context->Global(), std::size(argv), argv);
}

void ChromePermissionElementAgent::WillReleaseScriptContext(
    v8::Local<v8::Context> context,
    int32_t world_id) {
  if (world_id != 0) {
    return;
  }
  weak_factory_.InvalidateWeakPtrs();
  prompts_.clear();
  host_.reset();
  ResetScriptHandles();
}

void ChromePermissionElementAgent::OnDestruct() {
  delete this;
}

bool ChromePermissionElementAgent::InvokeMainWorldCallback(
    const v8::Global<v8::Function>& global_callback,
    base::FunctionRef<std::vector<v8::Local<v8::Value>>(v8::Isolate*)>
        build_args) {
  if (global_callback.IsEmpty()) {
    return false;
  }
  blink::WebLocalFrame* web_frame = render_frame()->GetWebFrame();
  if (!web_frame) {
    return false;
  }
  v8::Isolate* isolate = web_frame->GetAgentGroupScheduler()->Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = web_frame->MainWorldScriptContext();
  if (context.IsEmpty()) {
    return false;
  }
  v8::Context::Scope context_scope(context);
  v8::TryCatch try_catch(isolate);
  v8::Local<v8::Function> callback = global_callback.Get(isolate);
  v8::Local<v8::Context> callback_context;
  if (!callback->GetCreationContext(isolate).ToLocal(&callback_context) ||
      callback_context != context) {
    return false;
  }
  std::vector<v8::Local<v8::Value>> args = build_args(isolate);
  std::ignore = web_frame->CallFunctionEvenIfScriptDisabled(
      callback, v8::Undefined(isolate), static_cast<int>(args.size()),
      args.data());
  return true;
}

void ChromePermissionElementAgent::DispatchPreferredSize(
    const base::UnguessableToken& content_id,
    const gfx::Size& size) {
  InvokeMainWorldCallback(on_preferred_size_callback_,
                          [&](v8::Isolate* isolate) {
                            return std::vector<v8::Local<v8::Value>>{
                                gin::StringToV8(isolate, content_id.ToString()),
                                v8::Integer::New(isolate, size.width()),
                                v8::Integer::New(isolate, size.height())};
                          });
}

void ChromePermissionElementAgent::DispatchDecision(
    const base::UnguessableToken& content_id,
    bool allowed) {
  InvokeMainWorldCallback(on_decision_callback_, [&](v8::Isolate* isolate) {
    return std::vector<v8::Local<v8::Value>>{
        gin::StringToV8(isolate, content_id.ToString()),
        v8::Boolean::New(isolate, allowed)};
  });
}

void ChromePermissionElementAgent::HandleCreatePrompt(
    v8::Local<v8::Function> callback) {
  v8::Isolate* isolate =
      render_frame()->GetWebFrame()->GetAgentGroupScheduler()->Isolate();
  v8::Global<v8::Function> global_callback(isolate, callback);
  EnsureHostBound();
  mojo::PendingRemote<mojom::ChromePermissionPrompt> prompt_remote;
  mojo::PendingReceiver<mojom::ChromePermissionPrompt> prompt_receiver =
      prompt_remote.InitWithNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ChromePermissionClient> client_remote;
  mojo::PendingReceiver<mojom::ChromePermissionClient> client_receiver =
      client_remote.InitWithNewPipeAndPassReceiver();
  host_->CreatePrompt(
      std::move(prompt_receiver), std::move(client_remote),
      base::BindOnce(&ChromePermissionElementAgent::OnPromptCreated,
                     weak_factory_.GetWeakPtr(), std::move(prompt_remote),
                     std::move(client_receiver), std::move(global_callback)));
}

void ChromePermissionElementAgent::OnPromptCreated(
    mojo::PendingRemote<mojom::ChromePermissionPrompt> prompt_remote,
    mojo::PendingReceiver<mojom::ChromePermissionClient> client_receiver,
    v8::Global<v8::Function> global_callback,
    const std::optional<base::UnguessableToken>& content_id) {
  base::WeakPtr<ChromePermissionElementAgent> self = weak_factory_.GetWeakPtr();
  const bool invoked =
      InvokeMainWorldCallback(global_callback, [&](v8::Isolate* isolate) {
        if (content_id.has_value()) {
          prompts_.emplace(*content_id,
                           std::make_unique<PromptBinding>(
                               this, *content_id, std::move(prompt_remote),
                               std::move(client_receiver)));
        }
        v8::Local<v8::Value> arg =
            content_id.has_value()
                ? gin::StringToV8(isolate, content_id->ToString())
                : v8::Null(isolate).As<v8::Value>();
        return std::vector<v8::Local<v8::Value>>{arg};
      });
  if (!self || !invoked || !content_id.has_value()) {
    return;
  }
  if (auto it = prompts_.find(*content_id); it != prompts_.end()) {
    it->second->Activate();
  }
}

void ChromePermissionElementAgent::HandleDestroyPrompt(
    const std::string& content_id) {
  std::optional<base::UnguessableToken> token =
      base::UnguessableToken::DeserializeFromString(content_id);
  if (!token.has_value()) {
    return;
  }
  prompts_.erase(*token);
}

void ChromePermissionElementAgent::HandleUpdateRequest(
    const std::string& content_id,
    std::string conversation_id,
    std::vector<int32_t> read_tab_ids,
    std::vector<int32_t> actuate_tab_ids,
    std::vector<std::string> origins) {
  std::optional<base::UnguessableToken> token =
      base::UnguessableToken::DeserializeFromString(content_id);
  if (!token.has_value()) {
    return;
  }
  auto it = prompts_.find(*token);
  if (it == prompts_.end()) {
    return;
  }
  auto request = mojom::ChromePermissionRequest::New();
  request->conversation_id = std::move(conversation_id);
  request->read_tab_ids = std::move(read_tab_ids);
  request->actuate_tab_ids = std::move(actuate_tab_ids);
  for (const std::string& raw_origin : origins) {
    GURL gurl(raw_origin);
    if (!gurl.is_valid() || !gurl.SchemeIsHTTPOrHTTPS()) {
      continue;
    }
    url::Origin origin = url::Origin::Create(gurl);
    if (!origin.opaque()) {
      request->origins.push_back(std::move(origin));
    }
  }
  it->second->UpdateRequest(std::move(request));
}

void ChromePermissionElementAgent::HandleRegisterCallbacks(
    v8::Local<v8::Function> on_preferred_size,
    v8::Local<v8::Function> on_decision) {
  v8::Isolate* isolate =
      render_frame()->GetWebFrame()->GetAgentGroupScheduler()->Isolate();
  on_preferred_size_callback_.Reset(isolate, on_preferred_size);
  on_decision_callback_.Reset(isolate, on_decision);
}

void ChromePermissionElementAgent::EnsureHostBound() {
  if (host_.is_bound()) {
    return;
  }
  render_frame()->GetBrowserInterfaceBroker().GetInterface(
      host_.BindNewPipeAndPassReceiver());
}

void ChromePermissionElementAgent::ResetScriptHandles() {
  on_preferred_size_callback_.Reset();
  on_decision_callback_.Reset();
}

}  // namespace agents
