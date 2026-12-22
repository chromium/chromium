// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"

#include "third_party/blink/renderer/bindings/core/v8/local_window_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/script_state_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_sandbox_world_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/dom_visual_viewport.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/main_thread_debugger.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_node.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"
#include "third_party/blink/renderer/core/url/url_utils_read_only.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-proxy.h"

namespace blink {

namespace {

// Holds all sandbox world contexts of a window.
class SandboxWorldContextRegistry final
    : public GarbageCollected<SandboxWorldContextRegistry>,
      public Supplement<LocalDOMWindow> {
 public:
  static const char kSupplementName[];

  static SandboxWorldContextRegistry* FromIfExists(LocalDOMWindow& window) {
    return Supplement<LocalDOMWindow>::From<SandboxWorldContextRegistry>(
        window);
  }

  static SandboxWorldContextRegistry& From(LocalDOMWindow& window) {
    SandboxWorldContextRegistry* registry = FromIfExists(window);
    if (!registry) {
      registry = MakeGarbageCollected<SandboxWorldContextRegistry>(window);
      Supplement<LocalDOMWindow>::ProvideTo(window, registry);
    }
    return *registry;
  }

  explicit SandboxWorldContextRegistry(LocalDOMWindow& window)
      : Supplement<LocalDOMWindow>(window) {}

  void Add(ScriptState* script_state, SandboxWorldContext* context) {
    contexts_.Set(script_state, context);
  }
  void Remove(ScriptState* script_state) { contexts_.erase(script_state); }
  SandboxWorldContext* Find(ScriptState* script_state) const {
    auto it = contexts_.find(script_state);
    return it != contexts_.end() ? it->value.Get() : nullptr;
  }
  const HeapHashMap<Member<ScriptState>, Member<SandboxWorldContext>>&
  Contexts() const {
    return contexts_;
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(contexts_);
    Supplement<LocalDOMWindow>::Trace(visitor);
  }

 private:
  HeapHashMap<Member<ScriptState>, Member<SandboxWorldContext>> contexts_;
};

const char SandboxWorldContextRegistry::kSupplementName[] =
    "SandboxWorldContextRegistry";

// The getter of the `document` property of the global object.
void DocumentGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* script_state = ScriptState::ForCurrentRealm(info);
  SandboxWorldContext* context = SandboxWorldContext::From(script_state);
  if (!context || !context->IsAlive()) {
    // The world is destroyed. SandboxWorldNode members throw the same error.
    V8ThrowException::ThrowTypeError(
        info.GetIsolate(), SandboxWorldContext::kDestroyedWorldMessage);
    return;
  }
  SandboxWorldNode* document = context->WrapDocument();
  if (!document) {
    info.GetReturnValue().SetNull();
    return;
  }
  info.GetReturnValue().Set(
      ToV8Traits<SandboxWorldNode>::ToV8(script_state, document));
}

// The getter of the `window` and `self` aliases on the global object.
void WindowAliasGetterCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* script_state = ScriptState::ForCurrentRealm(info);
  auto* context = SandboxWorldContext::From(script_state);
  if (!context || !context->IsAlive()) {
    V8ThrowException::ThrowTypeError(
        info.GetIsolate(), SandboxWorldContext::kDestroyedWorldMessage);
    return;
  }
  info.GetReturnValue().Set(script_state->GetContext()->Global());
}

// Global `getComputedStyle(node, pseudoElement?)` returning a read-only style
// mirror without exposing a Blink CSSStyleDeclaration wrapper.
void GetComputedStyleCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* script_state = ScriptState::ForCurrentRealm(info);
  SandboxWorldContext* context = SandboxWorldContext::From(script_state);
  v8::Isolate* isolate = info.GetIsolate();
  if (!context || !context->IsAlive() || !context->ObjectMirror()) {
    V8ThrowException::ThrowTypeError(
        isolate, SandboxWorldContext::kDestroyedWorldMessage);
    return;
  }
  SandboxWorldNode* node =
      (info.Length() >= 1 && info[0]->IsObject())
          ? V8SandboxWorldNode::ToWrappable(isolate, info[0].As<v8::Object>())
          : nullptr;
  auto* element = (node && node->BelongsTo(context))
                      ? DynamicTo<Element>(node->GetNode())
                      : nullptr;
  if (!element) {
    V8ThrowException::ThrowTypeError(
        isolate,
        "Failed to execute 'getComputedStyle': parameter 1 is not of type "
        "'Element'.");
    return;
  }
  String pseudo_element;
  if (info.Length() >= 2 && !info[1]->IsUndefined() && !info[1]->IsNull()) {
    v8::Local<v8::String> pseudo_str;
    if (!info[1]->ToString(script_state->GetContext()).ToLocal(&pseudo_str)) {
      return;
    }
    pseudo_element = ToCoreString(isolate, pseudo_str);
  }
  v8::Local<v8::Proxy> style_proxy;
  if (context->ObjectMirror()
          ->CreateComputedStyleProxy(element, pseudo_element)
          .ToLocal(&style_proxy)) {
    info.GetReturnValue().Set(style_proxy);
  }
}

LocalDOMWindow* GetAliveWindowOrThrow(
    const v8::FunctionCallbackInfo<v8::Value>& info,
    ScriptState** out_script_state = nullptr,
    SandboxWorldContext** out_context = nullptr) {
  ScriptState* script_state = ScriptState::ForCurrentRealm(info);
  SandboxWorldContext* context = SandboxWorldContext::From(script_state);
  if (!context || !context->IsAlive() || !context->DomWindow()) {
    V8ThrowException::ThrowTypeError(
        info.GetIsolate(), SandboxWorldContext::kDestroyedWorldMessage);
    return nullptr;
  }
  if (out_script_state) {
    *out_script_state = script_state;
  }
  if (out_context) {
    *out_context = context;
  }
  return context->DomWindow();
}

void LocationGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* script_state = nullptr;
  SandboxWorldContext* context = nullptr;
  if (!GetAliveWindowOrThrow(info, &script_state, &context)) {
    return;
  }
  v8::Local<v8::Object> location_obj;
  if (context->CreateLocationObject(script_state).ToLocal(&location_obj)) {
    info.GetReturnValue().Set(location_obj);
  }
}

void UpdateLayoutForInspector(LocalDOMWindow* window) {
  if (Document* doc = window->document()) {
    doc->UpdateStyleAndLayout(DocumentUpdateReason::kInspector);
  }
}

void InnerWidthGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (LocalDOMWindow* window = GetAliveWindowOrThrow(info)) {
    UpdateLayoutForInspector(window);
    info.GetReturnValue().Set(window->innerWidth());
  }
}

void InnerHeightGetterCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (LocalDOMWindow* window = GetAliveWindowOrThrow(info)) {
    UpdateLayoutForInspector(window);
    info.GetReturnValue().Set(window->innerHeight());
  }
}

void ScrollXGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (LocalDOMWindow* window = GetAliveWindowOrThrow(info)) {
    UpdateLayoutForInspector(window);
    info.GetReturnValue().Set(window->scrollX());
  }
}

void ScrollYGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (LocalDOMWindow* window = GetAliveWindowOrThrow(info)) {
    UpdateLayoutForInspector(window);
    info.GetReturnValue().Set(window->scrollY());
  }
}

void DevicePixelRatioGetterCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (LocalDOMWindow* window = GetAliveWindowOrThrow(info)) {
    info.GetReturnValue().Set(window->devicePixelRatio());
  }
}

// Returns a fresh frozen snapshot of the visual viewport on each access
// (`visualViewport !== visualViewport`).
void VisualViewportGetterCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* script_state = nullptr;
  LocalDOMWindow* window = GetAliveWindowOrThrow(info, &script_state);
  if (!window) {
    return;
  }
  DOMVisualViewport* viewport = window->visualViewport();
  if (!viewport) {
    info.GetReturnValue().SetNull();
    return;
  }
  UpdateLayoutForInspector(window);
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = script_state->GetContext();
  v8::Local<v8::Object> obj = v8::Object::New(isolate);
  auto set_num = [&](const char* name, double val) -> bool {
    return obj
        ->CreateDataProperty(ctx, V8AtomicString(isolate, name),
                             v8::Number::New(isolate, val))
        .FromMaybe(false);
  };
  if (!set_num("offsetLeft", viewport->offsetLeft()) ||
      !set_num("offsetTop", viewport->offsetTop()) ||
      !set_num("pageLeft", viewport->pageLeft()) ||
      !set_num("pageTop", viewport->pageTop()) ||
      !set_num("width", viewport->width()) ||
      !set_num("height", viewport->height()) ||
      !set_num("scale", viewport->scale())) {
    return;
  }
  if (!obj->SetIntegrityLevel(ctx, v8::IntegrityLevel::kFrozen)
           .FromMaybe(false)) {
    return;
  }
  info.GetReturnValue().Set(obj);
}

void DefineReadOnlyGlobalGetter(v8::Isolate* isolate,
                                v8::Local<v8::Context> context,
                                v8::Local<v8::Object> global,
                                const char* name,
                                v8::FunctionCallback callback) {
  v8::Local<v8::Function> getter =
      v8::Function::New(context, callback, v8::Local<v8::Value>(), 0,
                        v8::ConstructorBehavior::kThrow,
                        v8::SideEffectType::kHasNoSideEffect)
          .ToLocalChecked();
  global->SetAccessorProperty(V8AtomicString(isolate, name), getter,
                              v8::Local<v8::Function>(), v8::DontDelete);
}

void DefineReadOnlyGlobalFunction(v8::Isolate* isolate,
                                  v8::Local<v8::Context> context,
                                  v8::Local<v8::Object> global,
                                  const char* name,
                                  v8::FunctionCallback callback,
                                  int length) {
  v8::Local<v8::Function> fn =
      v8::Function::New(context, callback, v8::Local<v8::Value>(), length,
                        v8::ConstructorBehavior::kThrow,
                        v8::SideEffectType::kHasNoSideEffect)
          .ToLocalChecked();
  CHECK(global
            ->DefineOwnProperty(context, V8AtomicString(isolate, name), fn,
                                static_cast<v8::PropertyAttribute>(
                                    v8::ReadOnly | v8::DontDelete))
            .FromMaybe(false));
}

void InstallSandboxGlobalBindings(v8::Isolate* isolate,
                                  v8::Local<v8::Context> context,
                                  v8::Local<v8::Object> global) {
  DefineReadOnlyGlobalGetter(isolate, context, global, "document",
                             DocumentGetterCallback);
  v8::Local<v8::Function> window_getter =
      v8::Function::New(
          context, WindowAliasGetterCallback, v8::Local<v8::Value>(), 0,
          v8::ConstructorBehavior::kThrow, v8::SideEffectType::kHasNoSideEffect)
          .ToLocalChecked();
  global->SetAccessorProperty(V8AtomicString(isolate, "window"), window_getter,
                              v8::Local<v8::Function>(), v8::DontDelete);
  global->SetAccessorProperty(V8AtomicString(isolate, "self"), window_getter,
                              v8::Local<v8::Function>(), v8::DontDelete);
  DefineReadOnlyGlobalFunction(isolate, context, global, "getComputedStyle",
                               GetComputedStyleCallback, 1);
  DefineReadOnlyGlobalGetter(isolate, context, global, "location",
                             LocationGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "innerWidth",
                             InnerWidthGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "innerHeight",
                             InnerHeightGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "scrollX",
                             ScrollXGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "scrollY",
                             ScrollYGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "pageXOffset",
                             ScrollXGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "pageYOffset",
                             ScrollYGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "devicePixelRatio",
                             DevicePixelRatioGetterCallback);
  DefineReadOnlyGlobalGetter(isolate, context, global, "visualViewport",
                             VisualViewportGetterCallback);
}

}  // namespace

const char SandboxWorldContext::kDestroyedWorldMessage[] =
    "The sandbox world is destroyed.";

// static
SandboxWorldContext* SandboxWorldContext::Create(LocalFrame& frame,
                                                 const String& world_name) {
  LocalDOMWindow* window = frame.DomWindow();
  // A destroyed window does not call ContextDestroyed() again. A world of
  // such a window would stay alive.
  if (!window || window->IsContextDestroyed()) {
    return nullptr;
  }
  v8::Isolate* isolate = window->GetIsolate();
  DOMWrapperWorld* world = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kInspectorSandbox);
  if (!world) {
    return nullptr;
  }
  if (!world_name.empty()) {
    DOMWrapperWorld::SetNonMainWorldHumanReadableName(world->GetWorldId(),
                                                      world_name);
  }
  // From this point, an attempt to create a wrapper of a different type in
  // this world fails a CHECK.
  world->SetSoleWrapperTypeForSandboxWorld(
      SandboxWorldNode::GetStaticWrapperTypeInfo());

  v8::HandleScope handle_scope(isolate);
  // Do not use the Window template. Instead, use a plain global object with a
  // kNonMasking named property interceptor so sandbox built-ins and own
  // bindings resolve first while unresolved globals fall through to
  // SandboxWorldObjectMirror, keeping `window === self === globalThis`.
  v8::Local<v8::ObjectTemplate> global_template =
      SandboxWorldObjectMirror::CreateGlobalTemplate(isolate);
  v8::Local<v8::Context> context = v8::Context::New(
      isolate, nullptr, global_template, v8::MaybeLocal<v8::Value>(),
      v8::DeserializeInternalFieldsCallback(), window->GetMicrotaskQueue());
  CHECK(!context.IsEmpty());
  // The default security token is the global object. No other context can
  // pass the V8 fast-path security check for this context.
  context->UseDefaultSecurityToken();

  ScriptState* script_state =
      MakeGarbageCollected<ScriptStateImpl>(context, world, *window);
  auto* sandbox_context =
      MakeGarbageCollected<SandboxWorldContext>(*window, script_state);
  SandboxWorldContextRegistry::From(*window).Add(script_state, sandbox_context);

  {
    ScriptState::Scope scope(script_state);
    v8::MicrotasksScope microtasks_scope(
        context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::Local<v8::Object> global = context->Global();
    // V8 installs WebAssembly in each context. WebAssembly is not an
    // ECMAScript built-in, and Blink connects it to the CSP and to the
    // network stack of the window. Remove it. As a second barrier,
    // V8Initializer::WasmCodeGenerationCheckCallback() denies compilation in
    // this world.
    CHECK(global->Delete(context, V8AtomicString(isolate, "WebAssembly"))
              .FromMaybe(false));
    InstallSandboxGlobalBindings(isolate, context, global);
  }

  MainThreadDebugger::Instance(isolate)->ContextCreated(
      script_state, &frame, window->GetSecurityOrigin());
  return sandbox_context;
}

// static
SandboxWorldContext* SandboxWorldContext::From(ScriptState* script_state) {
  if (!script_state->World().IsInspectorSandboxWorld()) {
    return nullptr;
  }
  auto* window =
      DynamicTo<LocalDOMWindow>(ExecutionContext::From(script_state));
  if (!window) {
    return nullptr;
  }
  auto* registry = SandboxWorldContextRegistry::FromIfExists(*window);
  if (!registry) {
    return nullptr;
  }
  return registry->Find(script_state);
}

// static
ScriptState* SandboxWorldContext::ScriptStateForWorld(
    LocalDOMWindow& window,
    const DOMWrapperWorld& world) {
  auto* registry = SandboxWorldContextRegistry::FromIfExists(window);
  if (!registry) {
    return nullptr;
  }
  // This lookup is rare. Each world has one context.
  for (ScriptState* script_state : registry->Contexts().Keys()) {
    if (&script_state->World() == &world && script_state->ContextIsValid()) {
      return script_state;
    }
  }
  return nullptr;
}

SandboxWorldContext::SandboxWorldContext(LocalDOMWindow& window,
                                         ScriptState* script_state)
    : ExecutionContextLifecycleObserver(&window),
      script_state_(script_state),
      context_(script_state->GetIsolate(), script_state->GetContext()),
      object_mirror_(MakeGarbageCollected<SandboxWorldObjectMirror>(this)) {}

SandboxWorldNode* SandboxWorldContext::Wrap(Node* node) {
  if (!node) {
    return nullptr;
  }
  auto it = nodes_.find(node);
  if (it != nodes_.end() && it->value) {
    return it->value.Get();
  }
  auto* sandbox_world_node = MakeGarbageCollected<SandboxWorldNode>(this, node);
  nodes_.Set(node, sandbox_world_node);
  return sandbox_world_node;
}

SandboxWorldNode* SandboxWorldContext::WrapDocument() {
  LocalDOMWindow* window = DomWindow();
  return window ? Wrap(window->document()) : nullptr;
}

v8::MaybeLocal<v8::Object> SandboxWorldContext::CreateLocationObject(
    ScriptState* script_state) const {
  LocalDOMWindow* window = DomWindow();
  CHECK(IsAlive() && window);
  CHECK(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> ctx = script_state->GetContext();
  v8::Context::Scope context_scope(ctx);
  const KURL& raw_url = window->Url();
  const KURL& url = raw_url.IsValid() ? raw_url : BlankUrl();
  v8::Local<v8::Object> obj = v8::Object::New(isolate);
  auto set_str = [&](const char* name, const String& value) -> bool {
    return obj
        ->CreateDataProperty(ctx, V8AtomicString(isolate, name),
                             V8String(isolate, value))
        .FromMaybe(false);
  };
  if (!set_str("href", url.StrippedForUseAsHref()) ||
      !set_str("origin", UrlUtilsReadOnly::origin(url)) ||
      !set_str("protocol", UrlUtilsReadOnly::protocol(url)) ||
      !set_str("host", UrlUtilsReadOnly::host(url)) ||
      !set_str("hostname", UrlUtilsReadOnly::hostname(url)) ||
      !set_str("port", UrlUtilsReadOnly::port(url)) ||
      !set_str("pathname", UrlUtilsReadOnly::pathname(url)) ||
      !set_str("search", UrlUtilsReadOnly::search(url)) ||
      !set_str("hash", UrlUtilsReadOnly::hash(url))) {
    return v8::MaybeLocal<v8::Object>();
  }
  if (!obj->SetIntegrityLevel(ctx, v8::IntegrityLevel::kFrozen)
           .FromMaybe(false)) {
    return v8::MaybeLocal<v8::Object>();
  }
  return obj;
}

v8::Local<v8::Context> SandboxWorldContext::GetMainWorldContextIfInitialized()
    const {
  LocalDOMWindow* window = DomWindow();
  if (!window || !window->GetFrame()) {
    return v8::Local<v8::Context>();
  }
  LocalWindowProxy* proxy = window->GetFrame()->WindowProxyMaybeUninitialized(
      DOMWrapperWorld::MainWorld(window->GetIsolate()));
  if (!proxy) {
    return v8::Local<v8::Context>();
  }
  return proxy->ContextIfInitialized();
}

void SandboxWorldContext::ContextDestroyed() {
  if (!script_state_) {
    return;
  }
  ScriptState* script_state = script_state_.Release();
  v8::Isolate* isolate = script_state->GetIsolate();
  {
    v8::HandleScope handle_scope(isolate);
    object_mirror_->Invalidate(isolate);
    object_mirror_ = nullptr;
  }
  if (auto* window =
          DynamicTo<LocalDOMWindow>(ExecutionContext::From(script_state))) {
    if (auto* registry = SandboxWorldContextRegistry::FromIfExists(*window)) {
      registry->Remove(script_state);
    }
  }
  // A script or a CDP object group can retain a SandboxWorldNode wrapper.
  // Drop the node references, so that a retained wrapper does not keep a
  // node alive that is no longer in the document.
  for (const auto& entry : nodes_) {
    if (SandboxWorldNode* sandbox_world_node = entry.value) {
      sandbox_world_node->Detach();
    }
  }
  nodes_.clear();
  if (script_state->ContextIsValid()) {
    MainThreadDebugger::Instance(isolate)->ContextWillBeDestroyed(script_state);
    script_state->DisposePerContextData();
  }
  context_.Reset();
}

void SandboxWorldContext::Trace(Visitor* visitor) const {
  visitor->Trace(script_state_);
  visitor->Trace(context_);
  visitor->Trace(object_mirror_);
  visitor->Trace(nodes_);
  ExecutionContextLifecycleObserver::Trace(visitor);
}

}  // namespace blink
