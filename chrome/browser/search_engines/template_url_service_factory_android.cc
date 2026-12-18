// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/search_engines/template_url_service_factory.h"

#include "chrome/browser/profiles/profile.h"
#include "components/search_engines/template_url_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/search_engines/android/jni_headers/TemplateUrlServiceFactory_jni.h"

static jni_zero::ScopedJavaLocalRef<jobject>
JNI_TemplateUrlServiceFactory_GetTemplateUrlService(JNIEnv* env,
                                                    Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M163);
  return TemplateURLServiceFactory::GetForProfile(profile)->GetJavaObject();
}

DEFINE_JNI(TemplateUrlServiceFactory)
