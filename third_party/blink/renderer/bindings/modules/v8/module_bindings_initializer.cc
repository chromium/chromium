// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/modules/v8/module_bindings_initializer.h"

#include "third_party/blink/renderer/bindings/modules/v8/init_idl_interfaces.h"
#include "third_party/blink/renderer/bindings/modules/v8/properties_per_feature_installer.h"
#include "third_party/blink/renderer/bindings/modules/v8/serialization/serialized_script_value_for_modules_factory.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_context_snapshot_impl.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_webgl2_rendering_context_webgpu.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_webgl_rendering_context_webgpu.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/bindings/extensions_registry.h"
#include "third_party/blink/renderer/platform/bindings/origin_trial_features.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_set_return_value.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

template <typename V8Interface>
void InstallLazyConstructor(v8::Isolate* isolate,
                            v8::Local<v8::Context> context,
                            v8::Local<v8::Object> global,
                            const char* name) {
  global
      ->SetLazyDataProperty(
          context, V8AtomicString(isolate, name),
          [](v8::Local<v8::Name>,
             const v8::PropertyCallbackInfo<v8::Value>& info) {
            bindings::V8SetReturnValue(
                info, V8Interface::GetWrapperTypeInfo(),
                bindings::V8ReturnValue::kInterfaceObject);
          },
          v8::Local<v8::Value>(), v8::DontEnum,
          v8::SideEffectType::kHasNoSideEffect)
      .ToChecked();
}

// Aliases WebGLRenderingContext and WebGL2RenderingContext on the global object
// to the WebGPU-backed interfaces when WebGLOnWebGPU is enabled so instanceof
// and prototype checks match the contexts returned by getContext().
//
// TODO(crbug.com/413078308): Remove once WebGLOnWebGPU replaces the legacy
// WebGLRenderingContext and WebGL2RenderingContext classes.
void InstallWebGLOnWebGPUConstructors(ScriptState* script_state) {
  if (!RuntimeEnabledFeatures::WebGLOnWebGPUEnabled()) {
    return;
  }
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  const bool is_supported_scope =
      execution_context && (execution_context->IsWindow() ||
                            execution_context->IsWorkerGlobalScope());
  if (!is_supported_scope) {
    return;
  }

  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::Local<v8::Object> global = context->Global();
  InstallLazyConstructor<V8WebGLRenderingContextWebGPU>(
      isolate, context, global, "WebGLRenderingContext");
  InstallLazyConstructor<V8WebGL2RenderingContextWebGPU>(
      isolate, context, global, "WebGL2RenderingContext");
}

}  // namespace

void ModuleBindingsInitializer::Init() {
  bindings::InitIDLInterfaces();
  auto* old_installer =
      SetInstallPropertiesPerFeatureFunc(bindings::InstallPropertiesPerFeature);
  CHECK(!old_installer);
  ExtensionsRegistry::GetInstance().RegisterBlinkExtensionInstallCallback(
      &InstallWebGLOnWebGPUConstructors);
  V8ContextSnapshotImpl::Init();
  SerializedScriptValueFactory::Initialize(
      new SerializedScriptValueForModulesFactory);
}

}  // namespace blink
