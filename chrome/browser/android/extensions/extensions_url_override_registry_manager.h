// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_EXTENSIONS_EXTENSIONS_URL_OVERRIDE_REGISTRY_MANAGER_H_
#define CHROME_BROWSER_ANDROID_EXTENSIONS_EXTENSIONS_URL_OVERRIDE_REGISTRY_MANAGER_H_

#include <memory>

#include "chrome/browser/android/extensions/extensions_url_override_state_tracker.h"
#include "chrome/browser/android/extensions/jni_headers/ExtensionsUrlOverrideRegistryManager_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace extensions {
// Listens to changes to the Native-level extensions URL registry and handles
// updates to Android classes.
class ExtensionsUrlOverrideRegistryManager
    : public ExtensionUrlOverrideStateTracker::StateListener {
 public:
  ExtensionsUrlOverrideRegistryManager(
      jni_zero::JavaRef<JExtensionsUrlOverrideRegistryManager> j_object,
      Profile* profile);
  virtual ~ExtensionsUrlOverrideRegistryManager();

  ExtensionsUrlOverrideRegistryManager(
      const ExtensionsUrlOverrideRegistryManager& client) = delete;
  ExtensionsUrlOverrideRegistryManager& operator=(
      const ExtensionsUrlOverrideRegistryManager& client) = delete;

  // Called by Java to destroy this object. Do not call directly in C++.
  void Destroy();

  void OnUrlOverrideEnabled(const std::string& chrome_url_path,
                            bool incognito_enabled) override;
  void OnUrlOverrideDisabled(const std::string& chrome_url_path) override;

  jni_zero::ScopedJavaGlobalRef<JExtensionsUrlOverrideRegistryManager>
      j_object_;
  std::unique_ptr<ExtensionUrlOverrideStateTracker> state_tracker_;
};
}  // namespace extensions

#endif  // CHROME_BROWSER_ANDROID_EXTENSIONS_EXTENSIONS_URL_OVERRIDE_REGISTRY_MANAGER_H_
