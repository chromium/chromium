// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/reader_mode/reader_mode_service_factory_android.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/reader_mode/reader_mode_service_factory.h"
#include "components/web_distiller/core/web_distiller_service_android.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/reader_mode/android/jni_headers/ReaderModeServiceFactory_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace reader_mode::android {

ScopedJavaLocalRef<JWebDistillerService>
ReaderModeServiceFactoryAndroid::GetForProfile(Profile* profile) {
  web_distiller::WebDistillerService* service =
      reader_mode::ReaderModeServiceFactory::GetForBrowserContext(profile);
  web_distiller::android::WebDistillerServiceAndroid* service_android =
      new web_distiller::android::WebDistillerServiceAndroid(service);
  return service_android->GetJavaObject();
}

static ScopedJavaLocalRef<JWebDistillerService>
JNI_ReaderModeServiceFactory_GetForProfile(Profile* profile) {
  return ReaderModeServiceFactoryAndroid::GetForProfile(profile);
}

}  // namespace reader_mode::android

DEFINE_JNI(ReaderModeServiceFactory)
