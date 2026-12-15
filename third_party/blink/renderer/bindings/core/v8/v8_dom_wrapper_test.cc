// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/bindings/v8_dom_wrapper.h"

#include <tuple>

#include "build/build_config.h"
#include "gin/public/gin_embedders.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_interface_bridge_base.h"
#include "third_party/blink/renderer/platform/bindings/v8_object_constructor.h"
#include "third_party/blink/renderer/platform/bindings/v8_per_context_data.h"
#include "third_party/blink/renderer/platform/bindings/wrapper_type_info.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-function-callback.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-script.h"
#include "v8/include/v8-template.h"
#include "v8/include/v8-value.h"

namespace blink {
namespace {

constexpr WrapperTypeInfo MakeWrapperTypeInfo(
    const char* interface_name,
    bindings::V8InterfaceBridgeBase::InstallInterfaceTemplateFuncType
        install_interface_template_func,
    bindings::V8InterfaceBridgeBase::InstallContextDependentPropertiesFuncType
        install_context_dependent_props_func = nullptr,
    WrapperTypeInfo::WrapperTypePrototype wrapper_type_prototype =
        WrapperTypeInfo::kWrapperTypeObjectPrototype) {
  return {
      {gin::kEmbedderBlink},
      install_interface_template_func,
      install_context_dependent_props_func,
      interface_name,
      nullptr,
      kLastScriptWrappableTag,
      kLastScriptWrappableTag,
      static_cast<unsigned int>(wrapper_type_prototype),
      WrapperTypeInfo::kObjectClassId,
      WrapperTypeInfo::kIdlInterface,
  };
}

void NoOpInstallInterfaceTemplate(v8::Isolate* isolate,
                                  const DOMWrapperWorld& world,
                                  v8::Local<v8::Template> interface_template) {}

class V8DOMWrapperTest : public testing::Test {
 protected:
  test::TaskEnvironment task_environment_;
};

TEST_F(V8DOMWrapperTest, CreateWrapperSucceedsWithoutScript) {
  static constexpr WrapperTypeInfo kWrapperTypeInfo =
      MakeWrapperTypeInfo("TestNormalWrapper", NoOpInstallInterfaceTemplate);

  V8TestingScope scope;

  // First call hits CreateWrapperFromCacheSlowCase; second hits the Clone fast
  // path.
  v8::Local<v8::Object> first =
      V8DOMWrapper::CreateWrapper(scope.GetScriptState(), &kWrapperTypeInfo);
  v8::Local<v8::Object> second =
      V8DOMWrapper::CreateWrapper(scope.GetScriptState(), &kWrapperTypeInfo);
  EXPECT_FALSE(first.IsEmpty());
  EXPECT_FALSE(second.IsEmpty());
  EXPECT_NE(first, second);
}

// Regression tests for crbug.com/594274469 and crbug.com/594074947.
// Death tests are excluded on Android because fork()-based death tests are not
// supported on Android test runners; guard the helpers too to avoid
// -Wunused-function.
#if !BUILDFLAG(IS_ANDROID)
class V8DOMWrapperDeathTest : public V8DOMWrapperTest {
 protected:
  void SetUp() override {
    V8DOMWrapperTest::SetUp();
    GTEST_FLAG_SET(death_test_style, "threadsafe");
  }
};

void RunScript(v8::Isolate* isolate, const StringView& source_text = "1 + 1") {
  v8::Local<v8::Context> context = isolate->GetCurrentContext();
  v8::Local<v8::Script> script =
      v8::Script::Compile(context, V8String(isolate, source_text))
          .ToLocalChecked();
  std::ignore = script->Run(context);
}

void DefineFunctionPrototypeGetter(v8::Isolate* isolate) {
  RunScript(isolate,
            "Object.defineProperty(Function.prototype, 'prototype', "
            "{ get() { return {}; } });");
}

void InstallRemovePrototypeTemplate(
    v8::Isolate* isolate,
    const DOMWrapperWorld& world,
    v8::Local<v8::Template> interface_template) {
  interface_template.As<v8::FunctionTemplate>()->RemovePrototype();
}

void ReentrantConstructorCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  RunScript(info.GetIsolate());
}

void InstallReentrantConstructor(v8::Isolate* isolate,
                                 const DOMWrapperWorld& world,
                                 v8::Local<v8::Template> interface_template) {
  interface_template.As<v8::FunctionTemplate>()->SetCallHandler(
      ReentrantConstructorCallback);
}

void InstallReentrantContextDependentProps(
    v8::Local<v8::Context> context,
    const DOMWrapperWorld& world,
    v8::Local<v8::Object> instance_object,
    v8::Local<v8::Object> prototype_object,
    v8::Local<v8::Object> interface_object,
    v8::Local<v8::Template> interface_template,
    bindings::V8InterfaceBridgeBase::FeatureSelector feature_selector) {
  RunScript(v8::Isolate::GetCurrent());
}

void InstallReentrantInterfaceTemplate(
    v8::Isolate* isolate,
    const DOMWrapperWorld& world,
    v8::Local<v8::Template> interface_template) {
  RunScript(isolate);
}

TEST_F(V8DOMWrapperDeathTest,
       DisallowJavascriptExecutionInCreateInterfaceObject) {
  static constexpr WrapperTypeInfo kWrapperTypeInfo = MakeWrapperTypeInfo(
      "TestReentrantCreateInterfaceObject", InstallRemovePrototypeTemplate);

  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();

  // InstallRemovePrototypeTemplate removes the function's own "prototype"
  // property so CreateInterfaceObject's "prototype" lookup falls through to the
  // JS getter defined on Function.prototype.
  DefineFunctionPrototypeGetter(isolate);

  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = V8ObjectConstructor::CreateInterfaceObject(
          &kWrapperTypeInfo, scope.GetContext(),
          DOMWrapperWorld::MainWorld(isolate), isolate,
          v8::Local<v8::Function>(),
          V8ObjectConstructor::CreationMode::kDoNotInstallConditionalFeatures),
      "");
}

TEST_F(V8DOMWrapperDeathTest,
       DisallowJavascriptExecutionInCreateWrapperSlowCase) {
  static constexpr WrapperTypeInfo kWrapperTypeInfo = MakeWrapperTypeInfo(
      "TestReentrantCreateWrapper", InstallReentrantConstructor);

  V8TestingScope scope;

  EXPECT_DEATH_IF_SUPPORTED(std::ignore = V8DOMWrapper::CreateWrapper(
                                scope.GetScriptState(), &kWrapperTypeInfo),
                            "");
}

TEST_F(V8DOMWrapperDeathTest,
       DisallowJavascriptExecutionInConstructorForTypeSlowCase) {
  static constexpr WrapperTypeInfo kWrapperTypeInfo = MakeWrapperTypeInfo(
      "TestReentrantConstructorForType", NoOpInstallInterfaceTemplate,
      InstallReentrantContextDependentProps);

  V8TestingScope scope;

  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore =
          scope.GetScriptState()->PerContextData()->ConstructorForType(
              &kWrapperTypeInfo),
      "");
}

TEST_F(V8DOMWrapperDeathTest, DisallowJavascriptExecutionInPrototypeForType) {
  static constexpr WrapperTypeInfo kWrapperTypeInfo = MakeWrapperTypeInfo(
      "TestReentrantPrototypeForType", InstallRemovePrototypeTemplate, nullptr,
      WrapperTypeInfo::kWrapperTypeNoPrototype);

  V8TestingScope scope;

  // Populate constructor_map_ first so PrototypeForType hits the cached
  // constructor path; InstallRemovePrototypeTemplate removes its own
  // "prototype" property so lookup falls through to the Function.prototype
  // getter.
  std::ignore = scope.GetScriptState()->PerContextData()->ConstructorForType(
      &kWrapperTypeInfo);
  DefineFunctionPrototypeGetter(scope.GetIsolate());

  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = scope.GetScriptState()->PerContextData()->PrototypeForType(
          &kWrapperTypeInfo),
      "");
}

TEST_F(V8DOMWrapperDeathTest,
       DisallowJavascriptExecutionInDetachedContextCreateWrapper) {
  static constexpr WrapperTypeInfo kWrapperTypeInfo = MakeWrapperTypeInfo(
      "TestReentrantDetachedCreateWrapper", InstallReentrantInterfaceTemplate);

  V8TestingScope scope;

  // DisposePerContextData() clears per-context data so CreateWrapper hits the
  // detached-context fallback branch.
  EXPECT_DEATH_IF_SUPPORTED(
      {
        scope.GetScriptState()->DisposePerContextData();
        std::ignore = V8DOMWrapper::CreateWrapper(scope.GetScriptState(),
                                                  &kWrapperTypeInfo);
      },
      "");
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace blink
