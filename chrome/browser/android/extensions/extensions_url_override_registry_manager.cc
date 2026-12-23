// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/extensions/extensions_url_override_registry_manager.h"

#include <jni.h>

#include <memory>

#include "base/android/jni_string.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "extensions/buildflags/buildflags.h"
#include "third_party/jni_zero/jni_zero.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/android/extensions/extensions_url_override_state_tracker_impl.h"
#endif

// Must come after all headers that specialize FromJniType() / ToJniType().
// This JNI header is generated from ExtensionsUrlOverrideRegistryManager.java.
#include "chrome/browser/android/extensions/jni_headers/ExtensionsUrlOverrideRegistryManager_jni.h"

namespace extensions {

static int64_t JNI_ExtensionsUrlOverrideRegistryManager_Initialize(
    jni_zero::JavaRef<JExtensionsUrlOverrideRegistryManager> j_object,
    Profile* profile) {
  ExtensionsUrlOverrideRegistryManager* extensions_url_override_manager =
      new ExtensionsUrlOverrideRegistryManager(j_object, profile);
  return reinterpret_cast<intptr_t>(extensions_url_override_manager);
}

void ExtensionsUrlOverrideRegistryManager::OnUrlOverrideEnabled(
    const std::string& chrome_url_path,
    bool incognito_enabled) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_object_->onUrlOverrideEnabled(env, chrome_url_path, incognito_enabled);
}

void ExtensionsUrlOverrideRegistryManager::OnUrlOverrideDisabled(
    const std::string& chrome_url_path) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_object_->onUrlOverrideDisabled(env, chrome_url_path);
}

ExtensionsUrlOverrideRegistryManager::ExtensionsUrlOverrideRegistryManager(
    jni_zero::JavaRef<JExtensionsUrlOverrideRegistryManager> j_object,
    Profile* profile)
    : j_object_(j_object) {
  if (!base::FeatureList::IsEnabled(
          chrome::android::kChromeNativeUrlOverriding)) {
    return;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  state_tracker_ =
      std::make_unique<ExtensionUrlOverrideStateTrackerImpl>(profile, this);
#endif
}

ExtensionsUrlOverrideRegistryManager::~ExtensionsUrlOverrideRegistryManager() =
    default;

void ExtensionsUrlOverrideRegistryManager::Destroy() {
  delete this;
}

}  // namespace extensions

DEFINE_JNI(ExtensionsUrlOverrideRegistryManager)
