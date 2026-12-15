// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/renderer/chrome_object_extensions_utils.h"

#include "base/memory/raw_ptr.h"
#include "base/test/task_environment.h"
#include "gin/converter.h"
#include "gin/public/isolate_holder.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-external.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-persistent-handle.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-script.h"
#include "v8/include/v8-template.h"

namespace content {
namespace {

class ChromeObjectExtensionsUtilsTest : public testing::Test {
 public:
  ChromeObjectExtensionsUtilsTest()
      : isolate_holder_(task_environment_.GetMainThreadTaskRunner(),
                        gin::IsolateHolder::IsolateType::kTest),
        isolate_scope_(isolate_holder_.isolate()),
        isolate_(isolate_holder_.isolate()) {}

 protected:
  void SetUp() override {
    v8::HandleScope handle_scope(isolate_);
    context_.Reset(isolate_, v8::Context::New(isolate_));
  }

  void TearDown() override { context_.Reset(); }

  v8::Local<v8::Value> RunScript(v8::Local<v8::Context> context,
                                 const char* source) {
    v8::Local<v8::Script> script =
        v8::Script::Compile(context, gin::StringToV8(isolate_, source))
            .ToLocalChecked();
    return script->Run(context).ToLocalChecked();
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  gin::IsolateHolder isolate_holder_;
  v8::Isolate::Scope isolate_scope_;
  raw_ptr<v8::Isolate> isolate_;
  v8::Global<v8::Context> context_;
};

TEST_F(ChromeObjectExtensionsUtilsTest, ReusesExistingSameContextOwnObject) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);

  v8::Local<v8::Object> existing = v8::Object::New(isolate_);
  ASSERT_TRUE(context->Global()
                  ->CreateDataProperty(
                      context, gin::StringToV8(isolate_, "chrome"), existing)
                  .FromMaybe(false));

  v8::Local<v8::Object> result = GetOrCreateChromeObject(isolate_, context);
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_TRUE(result->StrictEquals(existing));
}

TEST_F(ChromeObjectExtensionsUtilsTest, ReplacesCrossContextOwnObject) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Local<v8::Context> other_context = v8::Context::New(isolate_);

  v8::Local<v8::Object> foreign_object;
  {
    v8::Context::Scope other_scope(other_context);
    foreign_object = v8::Object::New(isolate_);
  }

  v8::Context::Scope context_scope(context);
  ASSERT_TRUE(context->Global()
                  ->CreateDataProperty(context,
                                       gin::StringToV8(isolate_, "chrome"),
                                       foreign_object)
                  .FromMaybe(false));

  v8::Local<v8::Object> result = GetOrCreateChromeObject(isolate_, context);
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_FALSE(result->StrictEquals(foreign_object));

  v8::Local<v8::Context> creation_context;
  ASSERT_TRUE(result->GetCreationContext(isolate_).ToLocal(&creation_context));
  EXPECT_EQ(creation_context, context);

  v8::Local<v8::Value> installed;
  ASSERT_TRUE(
      context->Global()
          ->GetRealNamedProperty(context, gin::StringToV8(isolate_, "chrome"))
          .ToLocal(&installed));
  EXPECT_TRUE(installed->StrictEquals(result));
}

TEST_F(ChromeObjectExtensionsUtilsTest, ReplacesSameContextProxyObject) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);

  RunScript(context, R"(
    globalThis.trapped = false;
    globalThis.chrome = new Proxy({}, {
      defineProperty() {
        globalThis.trapped = true;
        return true;
      }
    });
  )");

  v8::TryCatch try_catch(isolate_);
  v8::Local<v8::Object> result = GetOrCreateChromeObject(isolate_, context);
  EXPECT_FALSE(try_catch.HasCaught());
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_FALSE(result->IsProxy());
  ASSERT_TRUE(result
                  ->CreateDataProperty(
                      context, gin::StringToSymbol(isolate_, "loadTimes"),
                      v8::Object::New(isolate_))
                  .FromMaybe(false));
  EXPECT_FALSE(
      RunScript(context, "globalThis.trapped")->BooleanValue(isolate_));

  v8::Local<v8::Value> installed;
  ASSERT_TRUE(context->Global()
                  ->GetRealNamedProperty(
                      context, gin::StringToSymbol(isolate_, "chrome"))
                  .ToLocal(&installed));
  EXPECT_TRUE(installed->StrictEquals(result));
}

TEST_F(ChromeObjectExtensionsUtilsTest, DoesNotInvokeOwnAccessorGetter) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);

  RunScript(context, R"(
    globalThis.getterCalled = false;
    Object.defineProperty(globalThis, 'chrome', {
      configurable: true,
      get() {
        globalThis.getterCalled = true;
        return {};
      }
    });
  )");

  v8::TryCatch try_catch(isolate_);
  v8::Local<v8::Object> result = GetOrCreateChromeObject(isolate_, context);
  EXPECT_FALSE(try_catch.HasCaught());
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_FALSE(
      RunScript(context, "globalThis.getterCalled")->BooleanValue(isolate_));

  v8::Local<v8::Value> installed;
  ASSERT_TRUE(
      context->Global()
          ->GetRealNamedProperty(context, gin::StringToV8(isolate_, "chrome"))
          .ToLocal(&installed));
  EXPECT_TRUE(installed->StrictEquals(result));
}

TEST_F(ChromeObjectExtensionsUtilsTest, ToleratesNonConfigurableOwnProperty) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);

  RunScript(context, R"(
    Object.defineProperty(globalThis, 'chrome', {
      value: 42,
      configurable: false,
      writable: false,
    });
  )");

  v8::TryCatch try_catch(isolate_);
  v8::Local<v8::Object> result = GetOrCreateChromeObject(isolate_, context);
  EXPECT_FALSE(try_catch.HasCaught());
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_EQ(42, RunScript(context, "globalThis.chrome")
                    ->Int32Value(context)
                    .FromMaybe(0));
}

TEST_F(ChromeObjectExtensionsUtilsTest, EntersContextWhenNotEntered) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);

  v8::Local<v8::Object> result = GetOrCreateChromeObject(isolate_, context);
  ASSERT_FALSE(result.IsEmpty());

  v8::Local<v8::Context> creation_context;
  ASSERT_TRUE(result->GetCreationContext(isolate_).ToLocal(&creation_context));
  EXPECT_EQ(creation_context, context);
}

TEST_F(ChromeObjectExtensionsUtilsTest, IgnoresPrototypeChainNamedInterceptor) {
  v8::HandleScope handle_scope(isolate_);
  bool interceptor_called = false;
  v8::Local<v8::ObjectTemplate> proto_tmpl = v8::ObjectTemplate::New(isolate_);
  proto_tmpl->SetHandler(v8::NamedPropertyHandlerConfiguration(
      [](v8::Local<v8::Name> property,
         const v8::PropertyCallbackInfo<v8::Value>& info) {
        *static_cast<bool*>(info.Data().As<v8::External>()->Value(
            v8::kExternalPointerTypeTagDefault)) = true;
        info.GetReturnValue().Set(v8::Object::New(info.GetIsolate()));
        return v8::Intercepted::kYes;
      },
      nullptr, nullptr, nullptr, nullptr,
      v8::External::New(isolate_, &interceptor_called,
                        v8::kExternalPointerTypeTagDefault)));

  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);
  v8::Local<v8::Object> proto =
      proto_tmpl->NewInstance(context).ToLocalChecked();
  v8::Local<v8::Object> parent = v8::Object::New(isolate_);
  ASSERT_TRUE(parent->SetPrototype(context, proto).FromMaybe(false));

  v8::Local<v8::Object> result =
      GetOrCreateObject(isolate_, context, parent, "chrome");
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_FALSE(interceptor_called);

  v8::Local<v8::Value> installed;
  ASSERT_TRUE(parent
                  ->GetRealNamedProperty(
                      context, gin::StringToSymbol(isolate_, "chrome"))
                  .ToLocal(&installed));
  EXPECT_TRUE(installed->StrictEquals(result));
}

TEST_F(ChromeObjectExtensionsUtilsTest, ReplacesInterceptorBackedOwnProperty) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::ObjectTemplate> interceptor_tmpl =
      v8::ObjectTemplate::New(isolate_);
  interceptor_tmpl->SetHandler(v8::NamedPropertyHandlerConfiguration(
      [](v8::Local<v8::Name> property,
         const v8::PropertyCallbackInfo<v8::Value>& info) {
        return v8::Intercepted::kNo;
      }));

  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);
  v8::Local<v8::Object> interceptor_obj =
      interceptor_tmpl->NewInstance(context).ToLocalChecked();
  ASSERT_TRUE(interceptor_obj->HasNamedLookupInterceptor());
  ASSERT_TRUE(context->Global()
                  ->CreateDataProperty(context,
                                       gin::StringToSymbol(isolate_, "chrome"),
                                       interceptor_obj)
                  .FromMaybe(false));

  v8::Local<v8::Object> result = GetOrCreateChromeObject(isolate_, context);
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_FALSE(result->StrictEquals(interceptor_obj));
  EXPECT_FALSE(result->HasNamedLookupInterceptor());

  v8::Local<v8::Value> installed;
  ASSERT_TRUE(context->Global()
                  ->GetRealNamedProperty(
                      context, gin::StringToSymbol(isolate_, "chrome"))
                  .ToLocal(&installed));
  EXPECT_TRUE(installed->StrictEquals(result));
}

TEST_F(ChromeObjectExtensionsUtilsTest, HandlesProxyParent) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);

  v8::Local<v8::Object> proxy_parent = RunScript(context, R"(
        globalThis.proxyTrapped = false;
        new Proxy({}, {
          get() { globalThis.proxyTrapped = true; return {}; },
          has() { globalThis.proxyTrapped = true; return false; },
          defineProperty() { globalThis.proxyTrapped = true; return true; },
        });
      )")
                                           .As<v8::Object>();
  v8::TryCatch try_catch(isolate_);
  v8::Local<v8::Object> proxy_result =
      GetOrCreateObject(isolate_, context, proxy_parent, "nested");
  EXPECT_FALSE(try_catch.HasCaught());
  ASSERT_FALSE(proxy_result.IsEmpty());
  EXPECT_FALSE(
      RunScript(context, "globalThis.proxyTrapped")->BooleanValue(isolate_));
}

TEST_F(ChromeObjectExtensionsUtilsTest, HandlesNonExtensibleParent) {
  v8::HandleScope handle_scope(isolate_);
  v8::Local<v8::Context> context = context_.Get(isolate_);
  v8::Context::Scope context_scope(context);

  v8::Local<v8::Object> sealed_parent =
      RunScript(context, "Object.preventExtensions({})").As<v8::Object>();
  v8::TryCatch try_catch(isolate_);
  v8::Local<v8::Object> sealed_result =
      GetOrCreateObject(isolate_, context, sealed_parent, "nested");
  EXPECT_FALSE(try_catch.HasCaught());
  ASSERT_FALSE(sealed_result.IsEmpty());
  EXPECT_FALSE(sealed_parent
                   ->HasRealNamedProperty(
                       context, gin::StringToSymbol(isolate_, "nested"))
                   .FromMaybe(true));
}

}  // namespace
}  // namespace content
