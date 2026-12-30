// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/renderer/native_extension_bindings_system.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/trace_event/typed_macros.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "components/crx_file/id_util.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/renderer/render_thread.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_api.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/features/feature.h"
#include "extensions/common/features/feature_provider.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/manifest_handlers/content_capabilities_handler.h"
#include "extensions/common/manifest_handlers/devtools_page_handler.h"
#include "extensions/common/manifest_handlers/externally_connectable.h"
#include "extensions/common/mojom/api_permission_id.mojom.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/event_dispatcher.mojom.h"
#include "extensions/common/mojom/frame.mojom.h"
#include "extensions/common/mojom/host_id.mojom.h"
#include "extensions/common/mojom/response_wrapper.mojom.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/switches.h"
#include "extensions/common/utils/extension_utils.h"
#include "extensions/renderer/api/web_request_event_handling_tracker.h"
#include "extensions/renderer/api_activity_logger.h"
#include "extensions/renderer/bindings/api_binding_bridge.h"
#include "extensions/renderer/bindings/api_binding_hooks.h"
#include "extensions/renderer/bindings/api_binding_js_util.h"
#include "extensions/renderer/bindings/api_binding_util.h"
#include "extensions/renderer/console.h"
#include "extensions/renderer/extension_frame_helper.h"
#include "extensions/renderer/extension_interaction_provider.h"
#include "extensions/renderer/extension_js_runner.h"
#include "extensions/renderer/get_script_context.h"
#include "extensions/renderer/ipc_message_sender.h"
#include "extensions/renderer/module_system.h"
#include "extensions/renderer/renderer_extension_registry.h"
#include "extensions/renderer/renderer_frame_context_data.h"
#include "extensions/renderer/script_context.h"
#include "extensions/renderer/script_context_set_iterable.h"
#include "extensions/renderer/trace_util.h"
#include "extensions/renderer/worker_thread_util.h"
#include "gin/converter.h"
#include "gin/data_object_builder.h"
#include "gin/handle.h"
#include "gin/per_context_data.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration.mojom.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_origin_trials.h"
#include "url/origin.h"
#include "v8/include/cppgc/allocation.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-cppgc.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-template.h"

using perfetto::protos::pbzero::ChromeTrackEvent;

namespace extensions {

namespace {

constexpr char kBindingsSystemPerContextKey[] = "extension_bindings_system";

// Returns true if `api` begins with `root_api` followed by a period. For
// example, 'app.runtime' is a prefixed API of 'app'.
bool IsPrefixedAPI(std::string_view api, std::string_view root_api) {
  return api.size() > root_api.size() &&
         base::StartsWith(api, root_api, base::CompareCase::SENSITIVE) &&
         api[root_api.size()] == '.';
}

// Returns the first different level of the api specification between the given
// |api_name| and |reference|. For an api_name of 'app.runtime' and a reference
// of 'app', this returns 'app.runtime'. For an api_name of
// 'cast.streaming.session' and a reference of 'cast', this returns
// 'cast.streaming'. If reference is empty, this simply returns the first layer;
// so given 'app.runtime' and no reference, this returns 'app'.
std::string_view GetFirstDifferentAPIName(std::string_view api_name,
                                          std::string_view reference) {
  std::string_view::size_type dot =
      api_name.find('.', reference.empty() ? 0 : reference.size() + 1);
  if (dot == std::string_view::npos) {
    return api_name;
  }
  return api_name.substr(0, dot);
}

struct BindingsSystemPerContextData : public base::SupportsUserData::Data {
  BindingsSystemPerContextData(
      base::WeakPtr<NativeExtensionBindingsSystem> bindings_system)
      : bindings_system(bindings_system) {}
  ~BindingsSystemPerContextData() override {}

  v8::Global<v8::Object> api_object;
  v8::Global<v8::Object> internal_apis;
  base::WeakPtr<NativeExtensionBindingsSystem> bindings_system;
};

// If a `object_name` property exists on the context's global and is an object,
// returns that.
// If a `object_name` property exists but isn't an object, returns an empty
// Local.
// If no `object_name` property exists (or is undefined), creates a new
// object, assigns it to Global().<object_name>, and returns it.
v8::Local<v8::Object> GetOrCreateGlobalObjectProperty(
    v8::Local<v8::Context> context,
    const char* object_name) {
  // Ensure that the creation context for any new chrome object is |context|.
  v8::Context::Scope context_scope(context);

  // Blink uses `kScoped` microtasks policy; instantiate a scope here so that
  // V8 operations during context initialization do not trip microtask DCHECKs.
  v8::MicrotasksScope microtasks_scope(
      context, v8::MicrotasksScope::kDoNotRunMicrotasks);

  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  v8::Local<v8::String> object_string =
      gin::StringToSymbol(isolate, object_name);

  // Retrieve the property descriptor rather than using a direct `Get` to avoid
  // executing any user-defined getters or accessors on the global object.
  v8::Local<v8::Value> descriptor_value;
  if (!context->Global()
           ->GetOwnPropertyDescriptor(context, object_string)
           .ToLocal(&descriptor_value)) {
    return v8::Local<v8::Object>();
  }

  v8::Local<v8::Value> property_value;
  if (descriptor_value->IsUndefined()) {
    property_value = v8::Undefined(isolate);
  } else if (descriptor_value->IsObject()) {
    v8::Local<v8::Object> descriptor = descriptor_value.As<v8::Object>();
    v8::Local<v8::String> value_string = gin::StringToSymbol(isolate, "value");
    v8::Maybe<bool> has_value =
        descriptor->HasRealNamedProperty(context, value_string);
    // Only inspect the property value if this is a data descriptor. Accessor
    // descriptors (with getter/setter) will not have a "value" property, and we
    // must not invoke user accessors or use them for extension bindings.
    if (!has_value.IsJust() || !has_value.FromJust()) {
      return v8::Local<v8::Object>();
    }
    if (!descriptor->Get(context, value_string).ToLocal(&property_value)) {
      return v8::Local<v8::Object>();
    }
  } else {
    return v8::Local<v8::Object>();
  }

  v8::Local<v8::Object> requested_object;
  if (property_value->IsUndefined()) {
    requested_object = v8::Object::New(isolate);
    v8::Maybe<bool> success = context->Global()->CreateDataProperty(
        context, object_string, requested_object);
    if (!success.IsJust() || !success.FromJust()) {
      return v8::Local<v8::Object>();
    }
  } else if (property_value->IsObject()) {
    v8::Local<v8::Object> obj = property_value.As<v8::Object>();
    // The creation context of the `object_name` property could be different if
    // a different context (such as the parent of an about:blank iframe)
    // assigned it. Since in this case we know that the `object_name` object is
    // not the one we created, do not use it for bindings. This also avoids
    // weirdness of having bindings created in one context stored on a
    // `object_name` object from another.
    // TODO(devlin): There might be a way of detecting if the browser created
    // the `object_name` object. For instance, we could add a v8::Private to the
    // object we construct, and check if it's present. Unfortunately, we need to
    // a) track down each place we create the object (it's not just in
    // extensions) and also see how much that would break.
    if (obj->GetCreationContextChecked(isolate) == context) {
      requested_object = obj;
    }
  }

  return requested_object;
}

BindingsSystemPerContextData* GetBindingsDataFromContext(
    v8::Local<v8::Context> context) {
  gin::PerContextData* per_context_data = gin::PerContextData::From(context);
  if (!per_context_data || !binding::IsContextValid(context))
    return nullptr;  // Context is shutting down.

  auto* data = static_cast<BindingsSystemPerContextData*>(
      per_context_data->GetUserData(kBindingsSystemPerContextKey));
  CHECK(data);
  if (!data->bindings_system) {
    NOTREACHED() << "Context outlived bindings system.";
  }

  return data;
}

void AddConsoleError(v8::Local<v8::Context> context, const std::string& error) {
  ScriptContext* script_context = GetScriptContextFromV8Context(context);
  // Note: |script_context| may be null. During context tear down, we remove the
  // script context from the ScriptContextSet, so it's not findable by
  // GetScriptContextFromV8Context. In theory, we shouldn't be running any
  // bindings code after this point, but it seems that we are in at least some
  // places.
  // TODO(devlin): Investigate. At least one place this manifests is in
  // messaging binding tear down exhibited by
  // MessagingApiTest.MessagingBackgroundOnly.
  // console::AddMessage() can handle a null script context.
  console::AddMessage(script_context, blink::mojom::ConsoleMessageLevel::kError,
                      error);
}

// Returns the API schema indicated by |api_name|.
const base::DictValue& GetAPISchema(const std::string& api_name) {
  const base::DictValue* schema =
      ExtensionAPI::GetSharedInstance()->GetSchema(api_name);
  // Don't use CHECK() here so we capture the `api_name` in the logs.
  LOG_IF(FATAL, !schema) << "Unknown API " << api_name;
  return *schema;
}

// Returns true if the feature specified by |name| is available to the given
// |context|.
bool IsAPIFeatureAvailable(v8::Local<v8::Context> context,
                           const std::string& name) {
  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);
  return script_context->GetAvailability(name).is_available();
}

// Instantiates the binding object for the given |name|. |name| must specify a
// specific feature.
v8::Local<v8::Object> CreateRootBinding(v8::Local<v8::Context> context,
                                        ScriptContext* script_context,
                                        std::string_view name,
                                        APIBindingsSystem* bindings_system) {
  APIBindingHooks* hooks = nullptr;
  v8::Local<v8::Object> binding_object =
      bindings_system->CreateAPIInstance(name, context, &hooks);

  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  auto* bridge = cppgc::MakeGarbageCollected<APIBindingBridge>(
      isolate->GetCppHeap()->GetAllocationHandle(), hooks, context,
      binding_object, script_context->GetExtensionID(),
      std::string(script_context->GetContextTypeDescription()));
  v8::Local<v8::Value> native_api_bridge =
      bridge->GetWrapper(isolate).ToLocalChecked();
  script_context->module_system()->OnNativeBindingCreated(name,
                                                          native_api_bridge);

  return binding_object;
}

// Creates the binding object for the given |root_name|. This can be
// complicated, since APIs may have prefixed names, like 'app.runtime' or
// 'system.cpu'. This method accepts the first name (i.e., the key that we are
// looking for on the chrome object, such as 'app') and returns the fully
// instantiated binding, including prefixed APIs. That is, given 'app', this
// will instantiate 'app', 'app.runtime', and 'app.window'.
//
// NOTE(devlin): We could do the prefixed apis lazily; however, it's not clear
// how much of a win it would be. It's less overhead here than in the general
// case (instantiating a handful of APIs instead of all of them), and it's more
// likely they will be used (since the extension is already accessing the
// parent).
// TODO(devlin): We should be creating ObjectTemplates for these so that we only
// do this work once. APIBindings (for the single API) already do this.
v8::Local<v8::Object> CreateFullBinding(
    v8::Local<v8::Context> context,
    ScriptContext* script_context,
    APIBindingsSystem* bindings_system,
    const FeatureProvider* api_feature_provider,
    std::string_view root_name) {
  FeatureSpan features = api_feature_provider->GetAllFeatures();
  auto lower = std::ranges::lower_bound(features, root_name, std::less<>(),
                                        &Feature::name);
  CHECK(lower != features.end());

  // Some bindings have a prefixed name, like app.runtime, where 'app' and
  // 'app.runtime' are, in fact, separate APIs. It's also possible for a
  // context to have access to 'app.runtime', but not to 'app'. For this, we
  // either instantiate the 'app' binding fully (if the context has access), or
  // else use an empty object (so we can still instantiate 'app.runtime').
  v8::Local<v8::Object> root_binding;
  if ((*lower)->name() == root_name) {
    const Feature* feature = *lower;
    if (!feature->IsInternal() &&
        api_feature_provider->GetParent(*feature) == nullptr &&
        script_context->IsAnyFeatureAvailableToContext(
            *feature, CheckAliasStatus::NOT_ALLOWED)) {
      // If this feature is an alias for a different API, use the other binding
      // as the basis for the API contents.
      const std::string_view source_name =
          feature->source().empty() ? root_name : feature->source();
      root_binding = CreateRootBinding(context, script_context, source_name,
                                       bindings_system);
      if (!binding::IsContextValid(context)) {
        return v8::Local<v8::Object>();
      }
    }
    ++lower;
  }

  // Look for bindings nested below the root API. These start with the same base
  // name followed by a period, such as 'app.runtime' for 'app'.
  std::string_view last_binding_name;
  // The following loop is a little painful because we have crazy binding names
  // and syntaxes. The way this works is as follows:
  // Look at each feature after the root feature we passed in. If there exists
  // a (non-child) feature with a prefixed name, create the full binding for
  // the object that the next feature is on. Then, iterate past any features
  // already instantiated by that, and continue until there are no more features
  // prefixed by the root API.
  // As a concrete example, we can look at the cast APIs (cast and
  // cast.streaming.*)
  // Start with vanilla 'cast', and instantiate that.
  // Then iterate over features, and see 'cast.streaming.receiverSession'.
  // 'cast.streaming.receiverSession' is a prefixed API of 'cast', but we find
  // the first level of difference, which is 'cast.streaming', and instantiate
  // that object completely (through recursion).
  // The next feature is 'cast.streaming.rtpStream', but this is a prefixed API
  // of 'cast.streaming', which we just instantiated completely (including
  // 'cast.streaming.rtpStream'), so we continue.
  // Iterate until all cast.* features are created.
  // TODO(devlin): This is bonkers, but what's the better way? We could extract
  // this out to be a more readable Visitor implementation, but is it worth it
  // for this one place? Ideally, we'd have a less convoluted feature
  // representation (some kind of tree would make this trivial), but for now, we
  // have strings.
  // On the upside, most APIs are not prefixed at all, and this loop is never
  // entered.
  for (auto iter = lower;
       iter != features.end() && IsPrefixedAPI((*iter)->name(), root_name);
       ++iter) {
    const Feature* feature = *iter;
    if (feature->IsInternal()) {
      continue;
    }

    if (IsPrefixedAPI(feature->name(), last_binding_name)) {
      // Instantiating |last_binding_name| must have already instantiated
      // this feature.
      continue;
    }

    // If this API has a parent feature (and isn't marked 'noparent'),
    // then this must be a function or event, so we should not register.
    if (api_feature_provider->GetParent(*feature) != nullptr) {
      continue;
    }

    std::string_view binding_name =
        GetFirstDifferentAPIName(feature->name(), root_name);

    v8::Local<v8::Object> nested_binding =
        CreateFullBinding(context, script_context, bindings_system,
                          api_feature_provider, binding_name);
    if (!binding::IsContextValid(context)) {
      return v8::Local<v8::Object>();
    }
    // It's possible that we don't create a binding if no features or
    // prefixed features are available to the context.
    if (nested_binding.IsEmpty())
      continue;

    if (root_binding.IsEmpty())
      root_binding = v8::Object::New(v8::Isolate::GetCurrent());

    // The nested api name contains a '.', e.g. 'app.runtime', but we want to
    // expose it on the object simply as 'runtime'.
    // Cache the last_binding_name now before mangling it.
    last_binding_name = binding_name;
    DCHECK_NE(std::string_view::npos, binding_name.rfind('.'));
    std::string_view accessor_name =
        binding_name.substr(binding_name.rfind('.') + 1);
    v8::Local<v8::String> nested_name =
        gin::StringToSymbol(v8::Isolate::GetCurrent(), accessor_name);
    v8::Maybe<bool> success =
        root_binding->CreateDataProperty(context, nested_name, nested_binding);
    if (!success.IsJust() || !success.FromJust())
      return v8::Local<v8::Object>();
  }

  return root_binding;
}

std::string GetContextOwner(v8::Local<v8::Context> context) {
  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);
  const ExtensionId& extension_id = script_context->GetExtensionID();
  bool id_is_valid = crx_file::id_util::IdIsValid(extension_id);
  CHECK(id_is_valid || script_context->url().is_valid());
  // Use only origin for URLs to match browser logic in EventListener::ForURL().
  return id_is_valid
             ? extension_id
             : url::Origin::Create(script_context->url()).GetURL().spec();
}

// Returns true if the specified `context` can connect to any extension (and
// needs runtime for extension messaging APIs).
// This is different than just checking features because runtime's availability
// depends on the installed extensions and the active URL (in the case of
// extensions communicating with external websites).
bool CanWebpageContextConnectExternally(ScriptContext* context) {
  // TODO(devlin): This doesn't seem thread-safe with ServiceWorkers?
  for (const auto& extension :
       *RendererExtensionRegistry::Get()->GetMainThreadExtensionSet()) {
    const ExternallyConnectableInfo* info =
        extension->GetManifestData<ExternallyConnectableInfo>();
    if (info && info->matches.MatchesURL(context->url())) {
      return true;
    }
  }
  return false;
}

// The APIs that could potentially be available to webpage-like contexts.
// This is the list of possible features; most web pages will not have access
// to these APIs.
// Note: `runtime` and `test` may also be available, but are handled specially
// in UpdateBindingsForContext.
const std::string_view kWebAvailableFeatures[] = {
    "app",
    "webstorePrivate",
    "management",
};

// Determines if a JS stack trace capture should happen just before
// sending an API request to the browser.
bool ShouldCollectJSStackTrace(const APIRequestHandler::Request& request) {
  // NOTE: Please consider throttling the stack collection if you add any
  // methods here that may be expected to be called very frequently to reduce
  // any performance impacts.
  static constexpr const char* kApiMethods[] = {
      "tabs.create", "tabs.update", "tabs.remove", "tabs.captureVisibleTab",
      "cookies.get", "cookies.getAll"};

  if (!base::FeatureList::IsEnabled(
          extensions_features::kIncludeJSCallStackInExtensionApiRequest)) {
    return false;
  }
  if (!std::ranges::contains(kApiMethods, request.method_name)) {
    return false;
  }
  return true;
}

// A custom accessor for the `browser.devtools` property.
// The `devtools` API is special because it is injected by the DevTools frontend
// onto the `chrome` object, rather than being part of the standard extension
// API features. This accessor allows `browser.devtools` to dynamically reflect
// the state of `chrome.devtools`.
void BrowserDevtoolsAccessor(v8::Local<v8::Name> name,
                             const v8::PropertyCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = info.GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = info.Holder()->GetCreationContextChecked();
  v8::Context::Scope context_scope(context);
  v8::Local<v8::Object> chrome =
      GetOrCreateGlobalObjectProperty(context, "chrome");
  if (chrome.IsEmpty()) {
    return;
  }
  // This accessor returns the value of `chrome.devtools`. Note that this will
  // return whatever value is present on the `chrome` object, even if it is a
  // user-assigned value (e.g. `chrome.devtools = 3`). This is intentional to
  // ensure `browser.devtools` perfectly mirrors `chrome.devtools`. It is
  // necessary since chrome.devtools is set at runtime by the devtools frontend.
  v8::Local<v8::Value> val;
  if (chrome->Get(context, name).ToLocal(&val)) {
    info.GetReturnValue().Set(val);
  }
}

// Returns true if the context appears to be the extension's devtools page (as
// declared in the manifest) or a frame nested within it, and it is hosted by
// the devtools frontend. Note: Checking for `chrome.devtools` being defined
// would be much easier, but because it is injected by the DevTools frontend
// after bindings update we can't so we have to infer it this way.
bool IsDevToolsPageOrFrame(ScriptContext* context) {
  const Extension* extension = context->extension();
  if (!extension) {
    return false;
  }

  const GURL& devtools_page_url =
      chrome_manifest_urls::GetDevToolsPage(extension);
  if (devtools_page_url.is_empty()) {
    return false;
  }

  // Devtools page origin and extension origin are guaranteed to be the same.
  if (url::Origin::Create(context->url()) != extension->origin()) {
    return false;
  }

  // The devtools page is hosted in an iframe in the devtools frontend.
  blink::WebLocalFrame* web_frame = context->web_frame();
  if (!web_frame) {
    return false;
  }

  // To prevent false positives (e.g. manually navigating to the devtools page
  // in a regular tab), we must verify that the frame hierarchy is actually
  // rooted in the devtools frontend (which has the `devtools://` scheme).
  blink::WebFrame* parent = web_frame->Parent();
  while (parent) {
    if (parent->GetSecurityOrigin().Protocol().Utf8() ==
        content::kChromeDevToolsScheme) {
      return true;
    }
    parent = parent->Parent();
  }

  return false;
}

}  // namespace

NativeExtensionBindingsSystem::NativeExtensionBindingsSystem(
    Delegate* delegate,
    std::unique_ptr<IPCMessageSender> ipc_message_sender)
    : delegate_(delegate),
      ipc_message_sender_(std::move(ipc_message_sender)),
      web_request_event_handling_tracker_(
          std::make_unique<WebRequestEventHandlingTracker>(
              ipc_message_sender_.get())),
      api_system_(
          base::BindRepeating(&GetAPISchema),
          base::BindRepeating(&IsAPIFeatureAvailable),
          base::BindRepeating(&NativeExtensionBindingsSystem::SendRequest,
                              base::Unretained(this)),
          std::make_unique<ExtensionInteractionProvider>(),
          base::BindRepeating(
              &NativeExtensionBindingsSystem::OnEventListenerChanged,
              base::Unretained(this)),
          base::BindRepeating(&GetContextOwner),
          base::BindRepeating(&APIActivityLogger::LogAPICall,
                              ipc_message_sender_.get()),
          base::BindRepeating(&AddConsoleError),
          APILastError(base::BindRepeating(&GetLastErrorParents),
                       base::BindRepeating(&AddConsoleError))),
      messaging_service_(this) {}

NativeExtensionBindingsSystem::~NativeExtensionBindingsSystem() = default;

void NativeExtensionBindingsSystem::DidCreateScriptContext(
    ScriptContext* context) {
  v8::Isolate* isolate = context->isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> v8_context = context->v8_context();

  JSRunner::SetInstanceForContext(v8_context,
                                  std::make_unique<ExtensionJSRunner>(context));

  gin::PerContextData* per_context_data = gin::PerContextData::From(v8_context);
  DCHECK(per_context_data);
  DCHECK(!per_context_data->GetUserData(kBindingsSystemPerContextKey));

  api_system_.DidCreateContext(v8_context);

  auto data = std::make_unique<BindingsSystemPerContextData>(
      weak_factory_.GetWeakPtr());
  per_context_data->SetUserData(kBindingsSystemPerContextKey, std::move(data));

  if (get_internal_api_.IsEmpty()) {
    get_internal_api_.Set(
        isolate, v8::FunctionTemplate::New(
                     isolate, &NativeExtensionBindingsSystem::GetInternalAPI,
                     v8::Local<v8::Value>(), v8::Local<v8::Signature>(), 0,
                     v8::ConstructorBehavior::kThrow));
  }

  // Note: it's a shame we can't delay this (until, say, we knew an API would
  // actually be used), but it's needed for some of our crazier hooks, like
  // web/guest view.
  context->module_system()->SetGetInternalAPIHook(
      get_internal_api_.Get(isolate));
  context->module_system()->SetJSBindingUtilGetter(
      base::BindRepeating(&NativeExtensionBindingsSystem::GetJSBindingUtil,
                          weak_factory_.GetWeakPtr()));

  UpdateBindingsForContext(context);

  // Set the scripting params object for if we are running in a content script
  // context. This effectively checks that we are running in an isolated world
  // since main world script contexts have a different mojom::ContextType type.
  if (context->context_type() == mojom::ContextType::kContentScript) {
    SetScriptingParams(context);
  }
}

void NativeExtensionBindingsSystem::WillReleaseScriptContext(
    ScriptContext* context) {
  v8::HandleScope handle_scope(context->isolate());
  v8::Local<v8::Context> v8_context = context->v8_context();
  api_system_.WillReleaseContext(v8_context);
  // Clear the JSRunner only after everything else has been notified that the
  // context is being released.
  JSRunner::ClearInstanceForContext(v8_context);
}

void NativeExtensionBindingsSystem::UpdateBindingsForContext(
    ScriptContext* context) {
  v8::Isolate* isolate = context->isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> v8_context = context->v8_context();
  v8::Local<v8::Object> chrome =
      GetOrCreateGlobalObjectProperty(v8_context, "chrome");
  if (chrome.IsEmpty()) {
    return;
  }

  bool is_webpage = false;
  switch (context->context_type()) {
    case mojom::ContextType::kUnspecified:
    case mojom::ContextType::kWebPage:
    case mojom::ContextType::kPrivilegedWebPage:
      is_webpage = true;
      break;
    case mojom::ContextType::kPrivilegedExtension:
    case mojom::ContextType::kOffscreenExtension:
    case mojom::ContextType::kUnprivilegedExtension:
    case mojom::ContextType::kUserScript:
    case mojom::ContextType::kContentScript:
    case mojom::ContextType::kWebUi:
    case mojom::ContextType::kUntrustedWebUi:
    case mojom::ContextType::kAgentPage:
      is_webpage = false;
  }

  std::optional<v8::Local<v8::Object>> browser;
  // TODO(crbug.com/401226626): Determine if `browser` should be created in
  // WebUI script contexts, currently it is not.
  bool set_accessor_on_browser = false;
  const Extension* extension = context->extension();
  // Create `browser` accessor if this is an extension script context.
  if (extension && extension->is_extension()) {
    set_accessor_on_browser = true;
  } else if (is_webpage &&
             (CanWebpageContextConnectExternally(context) ||
              base::FeatureList::IsEnabled(
                  extensions_features::kExtensionBrowserNamespaceOnWebPages))) {
    // Create `browser` accessor if this is a web page and it can communicate
    // with an extension (meaning it will have an extension API enabled for it)
    // or we've explicitly enabled it for webpages.
    set_accessor_on_browser = true;
  }

  DCHECK(GetBindingsDataFromContext(v8_context));

  auto set_accessor =
      [chrome, &browser, isolate, v8_context,
       set_accessor_on_browser](std::string_view accessor_name) {
        v8::Local<v8::String> api_name =
            gin::StringToSymbol(isolate, accessor_name);
        v8::Maybe<bool> chrome_success = chrome->SetLazyDataProperty(
            v8_context, api_name, &BindingAccessor, api_name);
        if (!chrome_success.IsJust() || !chrome_success.FromJust()) {
          return false;
        }

        // Skip `app` API since it is not an extension developer API.
        if (set_accessor_on_browser && accessor_name != "app") {
          if (!browser) {
            browser = GetOrCreateGlobalObjectProperty(v8_context, "browser");
          }
          if (browser->IsEmpty()) {
            return false;
          }
          v8::Maybe<bool> browser_success = (*browser)->SetLazyDataProperty(
              v8_context, api_name, &BindingAccessor, api_name);
          if (!browser_success.IsJust() || !browser_success.FromJust()) {
            return false;
          }
        }

        return true;
      };

  auto set_restricted_accessor = [chrome, &browser, isolate, v8_context,
                                  set_accessor_on_browser](
                                     std::string_view accessor_name) {
    v8::Local<v8::String> api_name =
        gin::StringToSymbol(isolate, accessor_name);
    v8::Maybe<bool> chrome_success = chrome->SetLazyDataProperty(
        v8_context, api_name, &ThrowDeveloperModeRestrictedError, api_name);
    if (!chrome_success.IsJust() || !chrome_success.FromJust()) {
      return false;
    }

    // Skip `app` API since it is not an extension developer API.
    if (set_accessor_on_browser && accessor_name != "app") {
      if (!browser) {
        browser = GetOrCreateGlobalObjectProperty(v8_context, "browser");
      }
      if (browser->IsEmpty()) {
        return false;
      }
      v8::Maybe<bool> browser_success = (*browser)->SetLazyDataProperty(
          v8_context, api_name, &ThrowDeveloperModeRestrictedError, api_name);
      if (!browser_success.IsJust() || !browser_success.FromJust()) {
        return false;
      }
    }

    return true;
  };

  if (is_webpage) {
    // Hard-code registration of any APIs that are exposed to webpage-like
    // contexts, because it's more expensive to iterate over all the existing
    // features when only a handful could ever be available.
    // All of the same permission checks will still apply.
    // TODO(devlin): It could be interesting to apply this same logic to all
    // context types, especially on a given platform. Something to think about
    // for when we generate features.
    bool is_any_feature_available_to_page = false;
    for (std::string_view feature_name : kWebAvailableFeatures) {
      if (context->GetAvailability(feature_name).is_available()) {
        // chrome.app is exposed to all webpages, we ignore it for this check.
        if (feature_name != "app") {
          is_any_feature_available_to_page = true;
        }
        if (!set_accessor(feature_name)) {
          LOG(ERROR) << "Failed to create API on Chrome object.";
          return;
        }
      }
    }

    // The chrome.test API has a special case for web page contexts, where it is
    // available if the "--ExtensionTestApiOnWebPages" command line flag has
    // been used.
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kExtensionTestApiOnWebPages) &&
        context->GetAvailability("test").is_available()) {
      is_any_feature_available_to_page = true;
      if (!set_accessor("test")) {
        LOG(ERROR) << "Failed to create API on Chrome object.";
      }
    }

    // Runtime is special and needs to be provided in two cases:
    //  - If any extensions have specified themselves as externally connectable
    //  from this web page's URL.
    //  - If any features (other than app) were made available from the above
    //  checks. We need to do this in order to have runtime.lastError provided
    //  for reporting errors to API callbacks.
    if (CanWebpageContextConnectExternally(context) ||
        is_any_feature_available_to_page) {
      if (!set_accessor("runtime")) {
        LOG(ERROR) << "Failed to create API on Chrome object.";
      }
    }

    if (set_accessor_on_browser && !browser) {
      browser = GetOrCreateGlobalObjectProperty(v8_context, "browser");
    }
    UpdateContentCapabilities(context);
    return;
  }

  FeatureCache::FeatureNameVector features =
      feature_cache_.GetAvailableFeatures(
          context->context_type(), extension, context->url(),
          RendererFrameContextData(context->web_frame()));
  std::string_view last_accessor;
  for (const std::string& feature : features) {
    // If we've already set up an accessor for the immediate property of the
    // chrome object, we don't need to do more.
    if (IsPrefixedAPI(feature, last_accessor))
      continue;

    // We've found an API that's available to the extension. Normally, we will
    // expose this under the name of the feature (e.g., 'tabs'), but in some
    // cases, this will be a prefixed API, such as 'app.runtime'. Find what the
    // property on the chrome object is named, and use that. So in the case of
    // 'app.runtime', we surface a getter for simply 'app'.
    //
    // TODO(devlin): UpdateBindingsForContext can be called during context
    // creation, but also when e.g. permissions change. Do we need to be
    // checking for whether or not the API already exists on the object as well
    // as if we need to remove any existing APIs?
    std::string_view accessor_name =
        GetFirstDifferentAPIName(feature, std::string_view());
    last_accessor = accessor_name;
    if (!set_accessor(accessor_name)) {
      LOG(ERROR) << "Failed to create API on Chrome object.";
      return;
    }
  }

  FeatureCache::FeatureNameVector dev_mode_features =
      feature_cache_.GetDeveloperModeRestrictedFeatures(
          context->context_type(), extension, context->url(),
          RendererFrameContextData(context->web_frame()));

  for (const std::string& feature : dev_mode_features) {
    std::string_view accessor_name =
        GetFirstDifferentAPIName(feature, std::string_view());
    // This code only works for restricting top-level features to developer
    // mode. For sub-features, this would result in overwriting the accessor
    // for the root API object and restricting the whole API.
    DCHECK_EQ(accessor_name, feature);
    if (!set_restricted_accessor(accessor_name)) {
      LOG(ERROR) << "Failed to create API on Chrome object.";
      return;
    }
  }

  // If we're exposing the `browser` namespace, we need to ensure
  // `browser.devtools` can be accessed too. The `devtools` API is special
  // because it is not in `feature_cache_`, but is instead injected onto the
  // `chrome` object by the DevTools frontend (see ExtensionAPI.ts in
  // devtools-frontend) so it has it's own bespoke logic for whether it is set.
  if (set_accessor_on_browser && IsDevToolsPageOrFrame(context)) {
    if (!browser) {
      browser = GetOrCreateGlobalObjectProperty(v8_context, "browser");
    }
    if (browser && !browser->IsEmpty()) {
      v8::Local<v8::String> devtools_name =
          gin::StringToSymbol(isolate, "devtools");
      v8::Maybe<bool> browser_success = (*browser)->SetLazyDataProperty(
          v8_context, devtools_name, &BrowserDevtoolsAccessor, devtools_name);
      if (!browser_success.IsJust() || !browser_success.FromJust()) {
        LOG(ERROR) << "Failed to create API on Chrome object.";
      }
    }
  }

  // We don't need to check if `browser` was created here for extension
  // contexts because they are guaranteed to have at least one API registered
  // (e.g., 'runtime'), which will force the creation of the `browser` object
  // in `set_accessor`.
}

void NativeExtensionBindingsSystem::DispatchEventInContext(
    const std::string& event_name,
    const base::ListValue& event_args,
    const mojom::EventFilteringInfoPtr& filtering_info,
    ScriptContext* context) {
  // If the context is for an extension frame that is in the BackForwardCache,
  // drop the event. Content scripts, however, are part of the web page
  // lifecycle and have events queued by the renderer task runner while cached
  // (see ExtensionBackForwardCacheBrowserTest.StorageCallbackEvicts).
  if (context->web_frame() && context->web_frame()->IsInBackForwardCache() &&
      (context->context_type() == mojom::ContextType::kPrivilegedExtension ||
       context->context_type() == mojom::ContextType::kUnprivilegedExtension)) {
    return;
  }

  // Per-context webRequest events need special handling: register the context
  // before the event runs in it, so that a report during the dispatch finds
  // the pending entry. `blocking_dispatch` is nullopt for every other event.
  // TODO(crbug.com/494684626): Move this out of the generic dispatch path;
  // see DidDispatchEvent().
  const ExtensionId& extension_id = context->GetExtensionID();
  std::optional<WebRequestEventHandlingTracker::DispatchInfo>
      blocking_dispatch =
          WebRequestEventHandlingTracker::GetBlockingDispatchInfo(
              extension_id.empty() ? std::nullopt : std::optional(extension_id),
              event_name, event_args);
  if (blocking_dispatch && HasEventListenerInContext(event_name, context)) {
    web_request_event_handling_tracker_->ExpectReportFrom(*context,
                                                          *blocking_dispatch);
  }

  v8::HandleScope handle_scope(context->isolate());
  v8::Context::Scope context_scope(context->v8_context());
  api_system_.FireEventInContext(event_name, context->v8_context(), event_args,
                                 filtering_info.Clone());
}

void NativeExtensionBindingsSystem::DidDispatchEvent(
    const mojom::HostID& host_id,
    const std::string& event_name,
    const base::ListValue& event_args) {
  // For blocking per-context webRequest events, the browser awaits the
  // completion signal, even if no context had a matching listener. Once every
  // listener was notified, the completion signal waits only for the pending
  // context reports (and goes out at once if there are none).
  // `blocking_dispatch` is nullopt for every other event.
  std::optional<ExtensionId> extension_id;
  if (host_id.type == mojom::HostID::HostType::kExtensions &&
      !host_id.id.empty()) {
    extension_id = host_id.id;
  }
  std::optional<WebRequestEventHandlingTracker::DispatchInfo>
      blocking_dispatch =
          WebRequestEventHandlingTracker::GetBlockingDispatchInfo(
              std::move(extension_id), event_name, event_args);
  if (blocking_dispatch) {
    web_request_event_handling_tracker_->OnAllListenersNotified(
        *blocking_dispatch);
  }
}

bool NativeExtensionBindingsSystem::HasEventListenerInContext(
    const std::string& event_name,
    ScriptContext* context) {
  v8::HandleScope handle_scope(context->isolate());
  return api_system_.event_handler()->HasListenerForEvent(
      event_name, context->v8_context());
}

void NativeExtensionBindingsSystem::HandleResponse(
    int request_id,
    bool success,
    mojom::ResponseWrapperPtr response,
    const std::string& error,
    mojom::ExtraResponseDataPtr extra_data) {
  // Some API calls result in failure, but don't set an error. Use a generic and
  // unhelpful error string.
  // TODO(devlin): Track these down and fix them. See crbug.com/40485455.
  std::string error_or_default =
      !success && error.empty() ? "Unknown error." : error;
  if (response->is_json()) {
    api_system_.CompleteRequest(request_id, std::move(response->get_json()),
                                error_or_default, std::move(extra_data));
  } else {
    api_system_.CompleteRequest(request_id, response->get_list(),
                                error_or_default, std::move(extra_data));
  }
}

IPCMessageSender* NativeExtensionBindingsSystem::GetIPCMessageSender() {
  return ipc_message_sender_.get();
}

void NativeExtensionBindingsSystem::UpdateBindings(
    const ExtensionId& extension_id,
    bool permissions_changed,
    ScriptContextSetIterable* script_context_set) {
  if (permissions_changed) {
    // An empty extension ID indicates we update all extensions.
    if (extension_id.empty()) {
      feature_cache_.InvalidateAllExtensions();
    } else {
      feature_cache_.InvalidateExtension(extension_id);
    }
  }

  script_context_set->ForEach(
      GenerateHostIdFromExtensionId(extension_id),
      base::BindRepeating(
          &NativeExtensionBindingsSystem::UpdateBindingsForContext,
          // Called synchronously.
          base::Unretained(this)));
}

void NativeExtensionBindingsSystem::OnExtensionRemoved(const ExtensionId& id) {
  feature_cache_.InvalidateExtension(id);
}

v8::Local<v8::Object> NativeExtensionBindingsSystem::GetAPIObjectForTesting(
    ScriptContext* context,
    const std::string& api_name) {
  return GetAPIHelper(context->v8_context(),
                      gin::StringToSymbol(context->isolate(), api_name));
}

void NativeExtensionBindingsSystem::BindingAccessor(
    v8::Local<v8::Name> name,
    const v8::PropertyCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = info.GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = info.Holder()->GetCreationContextChecked();

  // Force binding creation in the owning context (even if another context is
  // calling in). This is also important to ensure that objects created through
  // the initialization process are all instantiated for the owning context.
  // See https://crbug.com/41375376.
  v8::Context::Scope context_scope(context);

  // We use info.Data() to store a real name here instead of using the
  // provided one to handle any weirdness from the caller (non-existent
  // strings, etc).
  CHECK(info.Data()->IsValue() && info.Data().As<v8::Value>()->IsString());
  v8::Local<v8::String> api_name = info.Data().As<v8::String>();
  v8::Local<v8::Object> binding = GetAPIHelper(context, api_name);
  if (!binding.IsEmpty())
    info.GetReturnValue().Set(binding);
}

void NativeExtensionBindingsSystem::ThrowDeveloperModeRestrictedError(
    v8::Local<v8::Name> name,
    const v8::PropertyCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = info.GetIsolate();
  CHECK(info.Data()->IsValue() && info.Data().As<v8::Value>()->IsString());
  isolate->ThrowException(v8::Exception::Error(gin::StringToV8(
      isolate,
      base::StringPrintf(
          "The '%s' API is only available for users in developer mode.",
          gin::V8ToString(isolate, info.Data().As<v8::Value>()).c_str()))));
  return;
}

// static
v8::Local<v8::Object> NativeExtensionBindingsSystem::GetAPIHelper(
    v8::Local<v8::Context> context,
    v8::Local<v8::String> api_name) {
  BindingsSystemPerContextData* data = GetBindingsDataFromContext(context);
  if (!data)
    return v8::Local<v8::Object>();

  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  v8::Local<v8::Object> apis;
  if (data->api_object.IsEmpty()) {
    apis = v8::Object::New(isolate);
    data->api_object = v8::Global<v8::Object>(isolate, apis);
  } else {
    apis = data->api_object.Get(isolate);
  }

  v8::Maybe<bool> has_property = apis->HasRealNamedProperty(context, api_name);
  if (!has_property.IsJust())
    return v8::Local<v8::Object>();

  if (has_property.FromJust()) {
    v8::Local<v8::Value> value =
        apis->GetRealNamedProperty(context, api_name).ToLocalChecked();
    DCHECK(value->IsObject());
    return value.As<v8::Object>();
  }

  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);
  std::string api_name_string;
  CHECK(
      gin::Converter<std::string>::FromV8(isolate, api_name, &api_name_string));

  v8::Local<v8::Object> root_binding = CreateFullBinding(
      context, script_context, &data->bindings_system->api_system_,
      FeatureProvider::GetAPIFeatures(), api_name_string);
  if (root_binding.IsEmpty())
    return v8::Local<v8::Object>();

  v8::Maybe<bool> success =
      apis->CreateDataProperty(context, api_name, root_binding);
  if (!success.IsJust() || !success.FromJust())
    return v8::Local<v8::Object>();

  return root_binding;
}

v8::Local<v8::Object> NativeExtensionBindingsSystem::GetLastErrorParents(
    v8::Local<v8::Context> context,
    v8::Local<v8::Object>* secondary_parent) {
  if (secondary_parent &&
      IsAPIFeatureAvailable(context, "extension.lastError")) {
    *secondary_parent = GetAPIHelper(
        context, gin::StringToSymbol(v8::Isolate::GetCurrent(), "extension"));
  }

  return GetAPIHelper(
      context, gin::StringToSymbol(v8::Isolate::GetCurrent(), "runtime"));
}

// static
void NativeExtensionBindingsSystem::GetInternalAPI(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  CHECK_EQ(1, info.Length());
  CHECK(info[0]->IsString());

  v8::Isolate* isolate = info.GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = isolate->GetCurrentContext();

  v8::Local<v8::String> v8_name = info[0].As<v8::String>();

  BindingsSystemPerContextData* data = GetBindingsDataFromContext(context);
  CHECK(data);

  v8::Local<v8::Object> internal_apis;
  if (data->internal_apis.IsEmpty()) {
    internal_apis = v8::Object::New(isolate);
    data->internal_apis.Reset(isolate, internal_apis);
  } else {
    internal_apis = data->internal_apis.Get(isolate);
  }

  v8::Maybe<bool> has_property =
      internal_apis->HasOwnProperty(context, v8_name);
  if (!has_property.IsJust())
    return;

  if (has_property.FromJust()) {
    // API was already instantiated.
    info.GetReturnValue().Set(
        internal_apis->GetRealNamedProperty(context, v8_name).ToLocalChecked());
    return;
  }

  std::string api_name = gin::V8ToString(isolate, info[0]);
  const Feature* feature = FeatureProvider::GetAPIFeature(api_name);
  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);
  if (!feature) {
    NOTREACHED() << "Feature not valid: " << api_name;
  } else if (!script_context->IsAnyFeatureAvailableToContext(
                 *feature, CheckAliasStatus::NOT_ALLOWED)) {
    NOTREACHED() << "Feature not available: " << api_name;
  }

  CHECK(feature->IsInternal());

  // We don't need to go through CreateFullBinding here because internal APIs
  // are always acquired through getInternalBinding and specified by full name,
  // rather than through access on the chrome object. So we can just instantiate
  // a binding keyed with any name, even a prefixed one (e.g.
  // 'app.currentWindowInternal').
  v8::Local<v8::Object> api_binding = CreateRootBinding(
      context, script_context, api_name, &data->bindings_system->api_system_);

  if (api_binding.IsEmpty())
    return;

  v8::Maybe<bool> success =
      internal_apis->CreateDataProperty(context, v8_name, api_binding);
  if (!success.IsJust() || !success.FromJust())
    return;

  info.GetReturnValue().Set(api_binding);
}

void NativeExtensionBindingsSystem::SendRequest(
    std::unique_ptr<APIRequestHandler::Request> request,
    v8::Local<v8::Context> context) {
  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);
  CHECK_NE(mojom::ContextType::kUnspecified, script_context->context_type())
      << "Attempting to send a request from an unspecified context type. "
      << "Request: " << request->method_name
      << ", Context: " << script_context->GetDebugString();
  TRACE_RENDERER_EXTENSION_EVENT("NativeExtensionBindingsSystem::SendRequest",
                                 script_context->GetExtensionID());

  GURL url;
  blink::WebLocalFrame* frame = script_context->web_frame();
  if (frame && !frame->GetDocument().IsNull())
    url = frame->GetDocument().Url();
  else
    url = script_context->url();

  auto params = mojom::RequestParams::New();
  params->name = request->method_name;
  params->arguments = std::move(request->arguments_list);
  params->blobs = std::move(request->blobs);
  params->extension_id = script_context->GetExtensionID();
  params->source_url = url;
  params->context_type = script_context->context_type();
  params->request_id = request->request_id;
  params->has_callback = request->has_async_response_handler;
  params->user_gesture = request->has_user_gesture;
  // The IPC sender will update these members, if appropriate.
  params->worker_thread_id = kMainThreadId;
  params->service_worker_version_id =
      blink::mojom::kInvalidServiceWorkerVersionId;
  CHECK_NE(mojom::ContextType::kUnspecified, script_context->context_type())
      << script_context->GetDebugString();

  if (!params->extension_id.empty() && ShouldCollectJSStackTrace(*request)) {
    params->js_callstack = script_context->GetStackTrace(/*frame_limit=*/5);
  }

  ipc_message_sender_->SendRequestIPC(script_context, std::move(params));
}

void NativeExtensionBindingsSystem::OnEventListenerChanged(
    const std::string& event_name,
    binding::EventListenersChanged change,
    const base::DictValue* filter,
    bool update_lazy_listeners,
    v8::Local<v8::Context> context) {
  ScriptContext* script_context = GetScriptContextFromV8ContextChecked(context);
  // We only remove a lazy listener if the listener removal was triggered
  // manually by the extension and the context is a lazy context.
  // Note: Check context_type() first to avoid accessing ExtensionFrameHelper on
  // a worker thread.
  bool is_lazy = update_lazy_listeners &&
                 (script_context->IsForServiceWorker() ||
                  ExtensionFrameHelper::IsContextForEventPage(script_context));

  switch (change) {
    case binding::EventListenersChanged::
        kFirstUnfilteredListenerForContextOwnerAdded:
      // Send a message to add a new listener since this is the first listener
      // for the context owner (e.g., extension).
      ipc_message_sender_->SendAddUnfilteredEventListenerIPC(script_context,
                                                             event_name);
      // Check if we need to add a lazy listener as well.
      [[fallthrough]];
    case binding::EventListenersChanged::
        kFirstUnfilteredListenerForContextAdded: {
      // If the listener is the first for the event page, we need to
      // specifically add a lazy listener.
      if (is_lazy) {
        ipc_message_sender_->SendAddUnfilteredLazyEventListenerIPC(
            script_context, event_name);
      }
      break;
    }
    case binding::EventListenersChanged::
        kLastUnfilteredListenerForContextOwnerRemoved:
      // Send a message to remove a listener since this is the last listener
      // for the context owner (e.g., extension).
      ipc_message_sender_->SendRemoveUnfilteredEventListenerIPC(script_context,
                                                                event_name);
      // Check if we need to remove a lazy listener as well.
      [[fallthrough]];
    case binding::EventListenersChanged::
        kLastUnfilteredListenerForContextRemoved: {
      // If the listener was the last for the event page, we need to remove
      // the lazy listener entry.
      if (is_lazy) {
        ipc_message_sender_->SendRemoveUnfilteredLazyEventListenerIPC(
            script_context, event_name);
      }
      break;
    }
    // TODO(crbug.com/40588885): This is broken, since we'll only add or
    // remove a lazy listener if it was the first/last for the context owner.
    // This means that if an extension registers a filtered listener on a page
    // and *then* adds one in the event page, we won't properly add the listener
    // as lazy.  This is an issue for both native and JS bindings, so for now,
    // let's settle for parity.
    case binding::EventListenersChanged::
        kFirstListenerWithFilterForContextOwnerAdded:
      DCHECK(filter);
      ipc_message_sender_->SendAddFilteredEventListenerIPC(
          script_context, event_name, *filter, is_lazy);
      break;
    case binding::EventListenersChanged::
        kLastListenerWithFilterForContextOwnerRemoved:
      DCHECK(filter);
      ipc_message_sender_->SendRemoveFilteredEventListenerIPC(
          script_context, event_name, *filter, is_lazy);
      break;
  }
}

void NativeExtensionBindingsSystem::GetJSBindingUtil(
    v8::Local<v8::Context> context,
    v8::Local<v8::Value>* binding_util_out) {
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  APIBindingJSUtil* util = cppgc::MakeGarbageCollected<APIBindingJSUtil>(
      isolate->GetCppHeap()->GetAllocationHandle(),
      api_system_.type_reference_map(), api_system_.request_handler(),
      api_system_.event_handler(), api_system_.exception_handler());
  *binding_util_out = util->GetWrapper(isolate).ToLocalChecked();
}

void NativeExtensionBindingsSystem::UpdateContentCapabilities(
    ScriptContext* context) {
  mojom::ContextType context_type = context->context_type();
  if (context_type != mojom::ContextType::kWebPage &&
      context_type != mojom::ContextType::kPrivilegedWebPage) {
    return;
  }

  // Must be called on main thread.
  DCHECK(!worker_thread_util::IsWorkerThread());

  APIPermissionSet permissions;
  for (const auto& extension :
       *RendererExtensionRegistry::Get()->GetMainThreadExtensionSet()) {
    blink::WebLocalFrame* web_frame = context->web_frame();
    GURL url = context->url();
    // We allow about:blank pages to take on the privileges of their parents if
    // they aren't sandboxed.
    if (web_frame && !web_frame->GetSecurityOrigin().IsOpaque()) {
      url = ScriptContext::GetEffectiveDocumentURLForContext(web_frame, url,
                                                             true);
    }
    const ContentCapabilitiesInfo& info =
        ContentCapabilitiesInfo::Get(extension.get());
    if (info.url_patterns.MatchesURL(url)) {
      APIPermissionSet new_permissions;
      APIPermissionSet::Union(permissions, info.permissions, &new_permissions);
      permissions = std::move(new_permissions);
    }
  }
  context->set_content_capabilities(std::move(permissions));
}

void NativeExtensionBindingsSystem::SetScriptingParams(ScriptContext* context) {
  if (!IsAPIFeatureAvailable(context->v8_context(), "scripting.globalParams"))
    return;

  v8::Local<v8::Object> scripting_object =
      GetAPIHelper(context->v8_context(),
                   gin::StringToSymbol(context->isolate(), "scripting"));
  if (scripting_object.IsEmpty())
    return;

  // Set the globalParams property on the chrome.scripting object if available.
  scripting_object
      ->CreateDataProperty(
          context->v8_context(),
          gin::StringToSymbol(context->isolate(), "globalParams"),
          gin::DataObjectBuilder(context->isolate()).Build())
      .Check();
}

}  // namespace extensions
