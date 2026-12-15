// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_RENDERER_CHROME_OBJECT_EXTENSIONS_UTILS_H_
#define CONTENT_PUBLIC_RENDERER_CHROME_OBJECT_EXTENSIONS_UTILS_H_

#include "content/common/content_export.h"
#include "v8/include/v8-local-handle.h"

#include <string>

namespace v8 {
class Context;
class Object;
class Isolate;
}  // namespace v8

namespace content {

// Gets or creates a "chrome" object as a real own data property on `context`'s
// global object. See `GetOrCreateObject()` for lookup and fallback semantics.
CONTENT_EXPORT v8::Local<v8::Object> GetOrCreateChromeObject(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context);

// Gets or creates a real own object property named `object_name` on `context`'s
// global object. See the 4-argument `GetOrCreateObject()` overload for details.
CONTENT_EXPORT v8::Local<v8::Object> GetOrCreateObject(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    const std::string& object_name);

// Gets or creates an object property `object_name` on `parent` without running
// any JavaScript:
// - Reuses an existing real own property only if reading it does not run
//   JavaScript and it holds a non-Proxy, non-module-namespace,
//   non-interceptor-backed object created in `context`.
// - Otherwise creates a new object and (when `parent` is not a Proxy, module
//   namespace, or interceptor-backed object) tries to install it via
//   `CreateDataProperty()`.
//
// Note: the returned object may not be reachable from `parent` if installation
// is skipped or fails (e.g., if `object_name` is non-configurable or `parent`
// is a Proxy, module namespace, or has a named lookup interceptor).
CONTENT_EXPORT v8::Local<v8::Object> GetOrCreateObject(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Object> parent,
    const std::string& object_name);

}  // namespace content

#endif  // CONTENT_PUBLIC_RENDERER_CHROME_OBJECT_EXTENSIONS_UTILS_H_
