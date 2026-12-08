// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_EXTENSIONS_API_DRIVER_HOOKS_DELEGATE_H_
#define CHROME_RENDERER_EXTENSIONS_API_DRIVER_HOOKS_DELEGATE_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "extensions/renderer/bindings/api_binding_hooks_delegate.h"
#include "v8/include/v8-forward.h"

namespace extensions {
class NativeRendererMessagingService;

// Custom native hooks for the chrome.driver API.
//
// Handles `chrome.driver.connect()` synchronously in the renderer by opening a
// JSON-serialized `runtime.Port` channel targeting `MessageTarget::DRIVER` via
// `NativeRendererMessagingService`.
class DriverHooksDelegate : public APIBindingHooksDelegate {
 public:
  explicit DriverHooksDelegate(
      NativeRendererMessagingService* messaging_service);
  DriverHooksDelegate(const DriverHooksDelegate&) = delete;
  DriverHooksDelegate& operator=(const DriverHooksDelegate&) = delete;
  ~DriverHooksDelegate() override;

  // APIBindingHooksDelegate:
  APIBindingHooks::RequestResult HandleRequest(
      const std::string& method_name,
      const APISignature* signature,
      v8::Local<v8::Context> context,
      v8::LocalVector<v8::Value>* arguments,
      const APITypeReferenceMap& refs) override;

 private:
  // Owned by value by `NativeExtensionBindingsSystem` alongside
  // `APIBindingsSystem`. Destroyed before `APIBindingsSystem` during teardown,
  // so it must not be dereferenced from `~DriverHooksDelegate()`.
  const raw_ptr<NativeRendererMessagingService> messaging_service_;
};

}  // namespace extensions

#endif  // CHROME_RENDERER_EXTENSIONS_API_DRIVER_HOOKS_DELEGATE_H_
