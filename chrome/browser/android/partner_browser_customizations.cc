// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/partner_browser_customizations.h"

#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/partnercustomizations/jni_headers/PartnerBrowserCustomizations_jni.h"

namespace android {

bool PartnerBrowserCustomizations::IsIncognitoDisabled() {
  return Java_PartnerBrowserCustomizations_isIncognitoDisabled(
      jni_zero::AttachCurrentThread());
}

}  // namespace android

DEFINE_JNI(PartnerBrowserCustomizations)
