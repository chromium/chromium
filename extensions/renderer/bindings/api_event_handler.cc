// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/renderer/bindings/api_event_handler.h"

#include <algorithm>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/supports_user_data.h"
#include "base/values.h"
#include "content/public/renderer/v8_value_converter.h"
#include "extensions/common/mojom/event_dispatcher.mojom.h"
#include "extensions/renderer/bindings/api_binding_util.h"
#include "extensions/renderer/bindings/api_response_validator.h"
#include "extensions/renderer/bindings/event_emitter.h"
#include "extensions/renderer/bindings/get_per_context_data.h"
#include "extensions/renderer/bindings/js_runner.h"
#include "gin/converter.h"
#include "gin/data_object_builder.h"
#include "gin/per_context_data.h"
#include "v8/include/cppgc/allocation.h"
#include "v8/include/v8-cppgc.h"

namespace extensions {

namespace {

constexpr char kFilterIdKey[] = "filterId";
constexpr char kEventNameKey[] = "eventName";

struct APIEventPerContextData : public base::SupportsUserData::Data {
  static constexpr char kPerContextDataKey[] = "extension_api_events";

  APIEventPerContextData(v8::Isolate* isolate) : isolate(isolate) {}
  ~APIEventPerContextData() override {
    DCHECK(emitters.empty())
        << "|emitters| should have been cleared by InvalidateContext()";
    DCHECK(massagers.empty())
        << "|massagers| should have been cleared by InvalidateContext()";
    DCHECK(dispatch_handlers.empty()) << "|dispatch_handlers| should have been "
                                         "cleared by InvalidateContext()";
    DCHECK(anonymous_emitters.empty())
        << "|anonymous_emitters| should have been cleared by "
        << "InvalidateContext()";
  }

  // The associated v8::Isolate. Since this object is cleaned up at context
  // destruction, this should always be valid.
  raw_ptr<v8::Isolate> isolate;

  // A map from event name -> event emitter.
  std::map<std::string, v8::Global<v8::Object>> emitters;

  // A map from event name -> argument massager.
  std::map<std::string, v8::Global<v8::Function>> massagers;

  // A map from event name -> event dispatch handler. A dispatch handler owns
  // the entire dispatch of its event: it matches and invokes listeners itself,
  // bypassing the emitter (which only carries listener registration).
  std::map<std::string, v8::Global<v8::Function>> dispatch_handlers;

  // The collection of anonymous events.
  std::vector<v8::Global<v8::Object>> anonymous_emitters;

  static APIEventPerContextData* GetFrom(v8::Local<v8::Context> context,
                                         CreatePerContextData should_create) {
    return GetPerContextData<APIEventPerContextData>(context, should_create,
                                                     v8::Isolate::GetCurrent());
  }
};

constexpr char APIEventPerContextData::kPerContextDataKey[];

void DispatchEvent(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = info.GetIsolate();
  v8::HandleScope handle_scope(isolate);
  if (info.Length() != 1 || !info[0]->IsArray()) {
    NOTREACHED();
  }

  v8::Local<v8::Context> context = isolate->GetCurrentContext();
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kDontCreateIfMissing);
  DCHECK(data);

  v8::Local<v8::Object> dispatch_data =
      info.Data().As<v8::Value>().As<v8::Object>();
  v8::Local<v8::Value> filter_id_value =
      dispatch_data->Get(context, gin::StringToSymbol(isolate, kFilterIdKey))
          .ToLocalChecked();
  CHECK(filter_id_value->IsInt32());
  int filter_id = filter_id_value.As<v8::Int32>()->Value();

  v8::Local<v8::Value> event_name_value =
      dispatch_data->Get(context, gin::StringToSymbol(isolate, kEventNameKey))
          .ToLocalChecked();
  CHECK(event_name_value->IsString());
  v8::Local<v8::String> event_name_string = event_name_value.As<v8::String>();
  std::string event_name;
  gin::ConvertFromV8(isolate, event_name_string, &event_name);

  auto iter = data->emitters.find(event_name);
  if (iter == data->emitters.end()) {
    return;
  }
  v8::Local<v8::Object> v8_emitter = iter->second.Get(isolate);

  // Converting `info[0]` to a vector of arguments can fail if script execution
  // (such as running getters during property conversion) throws an exception.
  v8::LocalVector<v8::Value> args(isolate);
  if (!gin::Converter<v8::LocalVector<v8::Value>>::FromV8(isolate, info[0],
                                                          &args)) {
    return;
  }

  // The conversion above re-enters JS (e.g., via getters on array properties)
  // which can synchronously invalidate the context (e.g., detaching an iframe).
  if (!binding::IsContextValid(context)) {
    return;
  }

  EventEmitter* emitter = nullptr;
  gin::Converter<EventEmitter*>::FromV8(isolate, v8_emitter, &emitter);
  CHECK(emitter);
  // Note: It's safe to use EventEmitter::FireSync() here because this should
  // only be triggered from a JS call, so we know JS is running.
  // TODO(devlin): It looks like the return result that requires this to be sync
  // is only used by the InputIME custom bindings; it would be kind of nice to
  // remove the dependency.
  mojom::EventFilteringInfoPtr filter = emitter->PopFilter(filter_id);
  info.GetReturnValue().Set(
      emitter->FireSync(context, &args, std::move(filter)));
}

// Builds a v8 array holding `arguments`, for handing to the JS dispatch helpers
// (argument massagers and event dispatch handlers).
v8::Local<v8::Array> BuildArgumentsArray(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    const v8::LocalVector<v8::Value>& arguments) {
  v8::Local<v8::Array> args_array = v8::Array::New(isolate, arguments.size());
  // Since this is a newly-constructed array and we're assigning data
  // properties, this shouldn't be able to fail or be visible by other script.
  for (size_t i = 0; i < arguments.size(); ++i) {
    v8::Maybe<bool> success = args_array->CreateDataProperty(
        context, static_cast<uint32_t>(i), arguments[i]);
    CHECK(success.ToChecked());
  }
  return args_array;
}

}  // namespace

APIEventHandler::APIEventHandler(
    const APIEventListeners::ListenersUpdated& listeners_changed,
    const APIEventListeners::ContextOwnerIdGetter& context_owner_id_getter,
    ExceptionHandler* exception_handler)
    : listeners_changed_(listeners_changed),
      context_owner_id_getter_(context_owner_id_getter),
      exception_handler_(exception_handler) {}
APIEventHandler::~APIEventHandler() = default;

void APIEventHandler::SetResponseValidator(
    std::unique_ptr<APIResponseValidator> validator) {
  api_response_validator_ = std::move(validator);
}

v8::Local<v8::Object> APIEventHandler::CreateEventInstance(
    const std::string& event_name,
    bool supports_filters,
    bool supports_lazy_listeners,
    int max_listeners,
    bool notify_on_change,
    v8::Local<v8::Context> context) {
  // We need a context scope since gin::CreateHandle only takes the isolate
  // and infers the context from that.
  // TODO(devlin): This could be avoided if gin::CreateHandle could take a
  // context directly.
  v8::Context::Scope context_scope(context);
  CHECK(binding::IsContextValid(context));

  APIEventListeners::ListenersUpdated updated =
      notify_on_change ? listeners_changed_ : base::DoNothing();
  std::unique_ptr<APIEventListeners> listeners;
  if (supports_filters) {
    listeners = std::make_unique<FilteredEventListeners>(
        updated, event_name, context_owner_id_getter_, max_listeners,
        supports_lazy_listeners, &listener_tracker_);
  } else {
    listeners = std::make_unique<UnfilteredEventListeners>(
        updated, event_name, context_owner_id_getter_, max_listeners,
        supports_lazy_listeners, &listener_tracker_);
  }

  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  auto* emitter = cppgc::MakeGarbageCollected<EventEmitter>(
      isolate->GetCppHeap()->GetAllocationHandle(), supports_filters,
      std::move(listeners), exception_handler_);
  v8::Local<v8::Object> emitter_object =
      emitter->GetWrapper(isolate).ToLocalChecked();
  CHECK(binding::IsContextValid(context));
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kCreateIfMissing);
  CHECK(data);
  CHECK(!data->emitters.contains(event_name));
  data->emitters[event_name] = v8::Global<v8::Object>(isolate, emitter_object);

  return emitter_object;
}

v8::Local<v8::Object> APIEventHandler::CreateAnonymousEventInstance(
    v8::Local<v8::Context> context) {
  v8::Context::Scope context_scope(context);
  CHECK(binding::IsContextValid(context));
  bool supports_filters = false;

  // Anonymous events are not tracked, and thus don't need a name or a context
  // owner.
  std::string empty_event_name;
  ListenerTracker* anonymous_listener_tracker = nullptr;
  std::unique_ptr<APIEventListeners> listeners =
      std::make_unique<UnfilteredEventListeners>(
          base::DoNothing(), empty_event_name,
          APIEventListeners::ContextOwnerIdGetter(), binding::kNoListenerMax,
          false, anonymous_listener_tracker);
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  auto* emitter = cppgc::MakeGarbageCollected<EventEmitter>(
      isolate->GetCppHeap()->GetAllocationHandle(), supports_filters,
      std::move(listeners), exception_handler_);
  v8::Local<v8::Object> emitter_object =
      emitter->GetWrapper(isolate).ToLocalChecked();
  CHECK(binding::IsContextValid(context));
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kCreateIfMissing);
  CHECK(data);
  data->anonymous_emitters.emplace_back(isolate, emitter_object);
  return emitter_object;
}

void APIEventHandler::InvalidateCustomEvent(v8::Local<v8::Context> context,
                                            v8::Local<v8::Object> event) {
  EventEmitter* emitter = nullptr;
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kDontCreateIfMissing);
  // This could happen if a port (or JS) invalidates an event following
  // context destruction.
  // TODO(devlin): Is it better to fail gracefully here, or track all these
  // down for determinism?
  if (!data) {
    return;
  }

  if (!gin::Converter<EventEmitter*>::FromV8(v8::Isolate::GetCurrent(), event,
                                             &emitter)) {
    NOTREACHED();
  }

  emitter->Invalidate(context);
  // Can't just use `find(listeners_, listener)` here because `v8::Global<T>`
  // and `v8::Local<T>` do not have a common reference type and thus do not
  // satisfy `std::equality_comparable_with<>`. We could project using
  // `v8::Global<T>::Get()`, but that's less efficient.
  auto emitter_entry = std::ranges::find_if(
      data->anonymous_emitters,
      [&event](const auto& emitter) { return emitter == event; });
  if (emitter_entry == data->anonymous_emitters.end()) {
    NOTREACHED();
  }

  data->anonymous_emitters.erase(emitter_entry);
}

void APIEventHandler::FireEventInContext(const std::string& event_name,
                                         v8::Local<v8::Context> context,
                                         const base::ListValue& args,
                                         mojom::EventFilteringInfoPtr filter) {
  // Don't bother converting arguments if there are no listeners.
  // NOTE(devlin): This causes a double data and EventEmitter lookup, since
  // the v8 version below also checks for listeners. This should be very cheap,
  // but if we were really worried we could refactor.
  if (!HasListenerForEvent(event_name, context)) {
    return;
  }

  // Note: since we only convert the arguments once, if a listener modifies an
  // object (including an array), other listeners will see that modification.
  // TODO(devlin): This is how it's always been, but should it be?
  std::unique_ptr<content::V8ValueConverter> converter =
      content::V8ValueConverter::Create();

  v8::LocalVector<v8::Value> v8_args(v8::Isolate::GetCurrent());
  v8_args.reserve(args.size());
  for (const auto& arg : args) {
    v8_args.push_back(converter->ToV8Value(arg, context));
  }

  FireEventInContext(event_name, context, &v8_args, std::move(filter),
                     /*on_dispatched_callback=*/v8::Local<v8::Function>(),
                     /*listener_error_callback=*/v8::Local<v8::Function>());
}

void APIEventHandler::FireEventInContext(
    const std::string& event_name,
    v8::Local<v8::Context> context,
    v8::LocalVector<v8::Value>* arguments,
    mojom::EventFilteringInfoPtr filter,
    v8::Local<v8::Function> on_dispatched_callback,
    v8::Local<v8::Function> listener_error_callback) {
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kDontCreateIfMissing);
  if (!data) {
    return;
  }

  v8::Isolate* isolate = v8::Isolate::GetCurrent();

  // An event dispatcher handler takes over the entire dispatch for this event:
  // it matches and invokes the context's listeners itself. Hand it the raw
  // arguments and bypass the emitter (which, for such events, only carries
  // listener registration) and the event-filter bookkeeping entirely.
  auto dispatch_handler_iter = data->dispatch_handlers.find(event_name);
  if (dispatch_handler_iter != data->dispatch_handlers.end()) {
    CHECK(on_dispatched_callback.IsEmpty())
        << "Can't use an on dispatched callback with an event dispatch "
           "handler.";
    CHECK(listener_error_callback.IsEmpty())
        << "Can't use a listener error callback with an event dispatch "
           "handler.";

    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Function> dispatch_handler =
        dispatch_handler_iter->second.Get(isolate);
    v8::Local<v8::Value> handler_args[] = {
        BuildArgumentsArray(isolate, context, *arguments)};
    JSRunner::Get(context)->RunJSFunction(dispatch_handler, context,
                                          handler_args);
    return;
  }

  auto iter = data->emitters.find(event_name);
  if (iter == data->emitters.end()) {
    return;
  }
  EventEmitter* emitter = nullptr;
  gin::Converter<EventEmitter*>::FromV8(isolate, iter->second.Get(isolate),
                                        &emitter);
  CHECK(emitter);

  auto massager_iter = data->massagers.find(event_name);
  if (massager_iter == data->massagers.end()) {
    // Validate the event arguments if there are no massagers (and validation is
    // enabled). Unfortunately, massagers both transform the event args from
    // unexpected -> expected and (badly!) from expected -> unexpected. As such,
    // we simply don't validate if there's a massager attached to the event.
    // TODO(crbug.com/40226845): Ideally, we'd be able to validate the response
    // after the massagers run. This requires fixing our schema for at least
    // chrome.permissions events.
    if (api_response_validator_) {
      api_response_validator_->ValidateEvent(context, event_name, *arguments);
    }

    emitter->Fire(context, arguments, std::move(filter), on_dispatched_callback,
                  listener_error_callback);
  } else {
    DCHECK(on_dispatched_callback.IsEmpty())
        << "Can't use an event on dispatched callback with argument massagers.";
    DCHECK(listener_error_callback.IsEmpty())
        << "Can't use a listener error callback with argument massagers.";

    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Function> massager = massager_iter->second.Get(isolate);
    v8::Local<v8::Array> args_array =
        BuildArgumentsArray(isolate, context, *arguments);

    // Curry in the native dispatch function. Some argument massagers take
    // extra liberties and call this asynchronously, so we can't just have the
    // massager return a modified array of arguments.
    // We don't store this in a template because the Data (event name) is
    // different for each instance. Luckily, this is called during dispatching
    // an event, rather than e.g. at initialization time.
    int filter_id = emitter->PushFilter(std::move(filter));

    v8::Local<v8::Object> dispatch_data =
        gin::DataObjectBuilder(isolate)
            .Set(kFilterIdKey, gin::ConvertToV8(isolate, filter_id))
            .Set(kEventNameKey, gin::ConvertToV8(isolate, event_name))
            .Build();

    v8::Local<v8::Function> dispatch_event =
        v8::Function::New(context, &DispatchEvent, std::move(dispatch_data))
            .ToLocalChecked();

    v8::Local<v8::Value> massager_args[] = {args_array, dispatch_event};
    JSRunner::Get(context)->RunJSFunction(massager, context, massager_args);
  }
}

void APIEventHandler::RegisterArgumentMassager(
    v8::Local<v8::Context> context,
    const std::string& event_name,
    v8::Local<v8::Function> massager) {
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kCreateIfMissing);
  DCHECK(!data->dispatch_handlers.contains(event_name));
  DCHECK(!data->massagers.contains(event_name));
  data->massagers[event_name].Reset(v8::Isolate::GetCurrent(), massager);
}

void APIEventHandler::RegisterEventDispatchHandler(
    v8::Local<v8::Context> context,
    const std::string& event_name,
    v8::Local<v8::Function> dispatch_handler) {
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kCreateIfMissing);
  DCHECK(!data->dispatch_handlers.contains(event_name));
  DCHECK(!data->massagers.contains(event_name));
  data->dispatch_handlers[event_name].Reset(v8::Isolate::GetCurrent(),
                                            dispatch_handler);
}

bool APIEventHandler::HasListenerForEvent(const std::string& event_name,
                                          v8::Local<v8::Context> context) {
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kDontCreateIfMissing);
  if (!data) {
    return false;
  }

  auto iter = data->emitters.find(event_name);
  if (iter == data->emitters.end()) {
    return false;
  }
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  EventEmitter* emitter = nullptr;
  gin::Converter<EventEmitter*>::FromV8(isolate, iter->second.Get(isolate),
                                        &emitter);
  CHECK(emitter);
  return emitter->HasListeners();
}

void APIEventHandler::InvalidateContext(v8::Local<v8::Context> context) {
  DCHECK(gin::PerContextData::From(context))
      << "Trying to invalidate an already-invalid context.";
  APIEventPerContextData* data = APIEventPerContextData::GetFrom(
      context, CreatePerContextData::kDontCreateIfMissing);
  if (!data) {
    return;
  }

  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  v8::HandleScope scope(isolate);

  // This loop *shouldn't* allow any self-modification (i.e., no listeners
  // should be added or removed as a result of the iteration). If that changes,
  // we'll need to cache the listeners elsewhere before iterating.
  for (const auto& pair : data->emitters) {
    EventEmitter* emitter = nullptr;
    gin::Converter<EventEmitter*>::FromV8(isolate, pair.second.Get(isolate),
                                          &emitter);
    CHECK(emitter);
    emitter->Invalidate(context);
  }
  for (const auto& global : data->anonymous_emitters) {
    EventEmitter* emitter = nullptr;
    gin::Converter<EventEmitter*>::FromV8(isolate, global.Get(isolate),
                                          &emitter);
    CHECK(emitter);
    emitter->Invalidate(context);
  }

  data->emitters.clear();
  data->massagers.clear();
  data->dispatch_handlers.clear();
  data->anonymous_emitters.clear();

  // InvalidateContext() is called shortly (and, theoretically, synchronously)
  // before the PerContextData is deleted. We have a check that guarantees that
  // no new EventEmitters are created after the PerContextData is deleted, so
  // no new emitters should be created after this point.
}

}  // namespace extensions
