// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEB_DISTILLER_CORE_WEB_DISTILLER_SERVICE_ANDROID_H_
#define COMPONENTS_WEB_DISTILLER_CORE_WEB_DISTILLER_SERVICE_ANDROID_H_

#include <stdint.h>

#include "base/memory/raw_ptr.h"
#include "components/web_distiller/core/android/jni_headers/WebDistillerService_shared_jni.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "third_party/jni_zero/jni_zero.h"

namespace web_distiller::android {

// Native implementation of WebDistillerService,
// provides access to Java DistilledPagePrefs.
class WebDistillerServiceAndroid {
 public:
  WebDistillerServiceAndroid(WebDistillerService* service);
  virtual ~WebDistillerServiceAndroid();
  void Destroy();
  // Returns native pointer to native DistilledPagePrefs registered with
  // WebDistillerService.
  int64_t GetDistilledPagePrefsPtr();
  // Returns a local reference to the Java WebDistillerService.
  jni_zero::ScopedJavaLocalRef<JWebDistillerService> GetJavaObject() const;

 private:
  // Points to a Java instance of WebDistillerService.
  jni_zero::ScopedJavaGlobalRef<JWebDistillerService> java_ref_;
  raw_ptr<WebDistillerService> service_;
};

}  // namespace web_distiller::android

#endif  // COMPONENTS_WEB_DISTILLER_CORE_WEB_DISTILLER_SERVICE_ANDROID_H_
