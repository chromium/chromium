// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_keyed_service_factory.h"

#include "chrome/browser/glic/android/glic_keyed_service_android.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/profiles/profile.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/glic/android/jni_headers/GlicKeyedServiceFactory_jni.h"

namespace glic {

static jni_zero::ScopedJavaLocalRef<JGlicKeyedService>
JNI_GlicKeyedServiceFactory_GetForProfile(Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M161);
  GlicKeyedService* service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  if (!service) {
    return nullptr;
  }

  // `GlicKeyedServiceImpl` implements `GlicKeyedService`; JNI mirror types have
  // a flat hierarchy.
  return GlicKeyedServiceAndroid::GetJavaObject(service)
      .As<JGlicKeyedService>();
}

}  // namespace glic

DEFINE_JNI(GlicKeyedServiceFactory)
