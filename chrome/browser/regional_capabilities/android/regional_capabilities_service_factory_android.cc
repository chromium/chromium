// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/regional_capabilities/regional_capabilities_service_factory.h"

#include "chrome/browser/profiles/profile.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/regional_capabilities/android/jni_headers/RegionalCapabilitiesServiceFactory_jni.h"

namespace regional_capabilities {

static jni_zero::ScopedJavaLocalRef<JRegionalCapabilitiesService>
JNI_RegionalCapabilitiesServiceFactory_GetRegionalCapabilitiesService(
    Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M162);
  return RegionalCapabilitiesServiceFactory::GetForProfile(profile)
      ->GetJavaObject();
}

}  // namespace regional_capabilities

DEFINE_JNI(RegionalCapabilitiesServiceFactory)
