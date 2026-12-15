// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/renderer/chrome_object_extensions_utils.h"

#include <tuple>

#include "gin/converter.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"

namespace content {

v8::Local<v8::Object> GetOrCreateChromeObject(v8::Isolate* isolate,
                                              v8::Local<v8::Context> context) {
  return GetOrCreateObject(isolate, context, "chrome");
}

v8::Local<v8::Object> GetOrCreateObject(v8::Isolate* isolate,
                                        v8::Local<v8::Context> context,
                                        const std::string& object_name) {
  v8::Local<v8::Object> global = context->Global();
  return GetOrCreateObject(isolate, context, global, object_name);
}

v8::Local<v8::Object> GetOrCreateObject(v8::Isolate* isolate,
                                        v8::Local<v8::Context> context,
                                        v8::Local<v8::Object> parent,
                                        const std::string& object_name) {
  v8::Context::Scope context_scope(context);
  v8::MicrotasksScope microtasks_scope(
      context, v8::MicrotasksScope::kDoNotRunMicrotasks);
  v8::Isolate::DisallowJavascriptExecutionScope disallow_js(
      isolate, v8::Isolate::DisallowJavascriptExecutionScope::THROW_ON_FAILURE);
  v8::TryCatch try_catch(isolate);
  if (parent->IsProxy() || parent->HasNamedLookupInterceptor() ||
      parent->IsModuleNamespaceObject()) {
    return v8::Object::New(isolate);
  }

  v8::Local<v8::String> key = gin::StringToSymbol(isolate, object_name);
  v8::Local<v8::Value> object_value;
  if (parent->HasRealNamedProperty(context, key).FromMaybe(false) &&
      parent->GetRealNamedProperty(context, key).ToLocal(&object_value) &&
      object_value->IsObject() && !object_value->IsProxy() &&
      !object_value->IsModuleNamespaceObject()) {
    v8::Local<v8::Object> existing_object = object_value.As<v8::Object>();
    v8::Local<v8::Context> creation_context;
    if (!existing_object->HasNamedLookupInterceptor() &&
        existing_object->GetCreationContext(isolate).ToLocal(
            &creation_context) &&
        creation_context == context) {
      return existing_object;
    }
  }

  try_catch.Reset();
  v8::Local<v8::Object> new_object = v8::Object::New(isolate);
  std::ignore = parent->CreateDataProperty(context, key, new_object);
  return new_object;
}

}  // namespace content
