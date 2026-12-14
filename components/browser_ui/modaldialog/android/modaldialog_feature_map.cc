// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/feature_map.h"
#include "base/no_destructor.h"
#include "components/browser_ui/modaldialog/android/features.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/browser_ui/modaldialog/android/modaldialog_jni_headers/ModalDialogFeatureMap_jni.h"

namespace browser_ui {

namespace {

// Array of features exposed through the Java ModalDialogFeatureMap API.
// Entries in this array may either refer to features defined in
// components/browser_ui/modaldialog/android/features.h or in other
// locations in the code base (e.g. content_features.h).
const base::Feature* const kFeaturesExposedToJava[] = {
    &kDialogsOnLargeFormFactors,
    &kModalDialogLayoutWithSystemInsets,
    &kModalDialogUiPolish,
};

// static
base::android::FeatureMap* GetFeatureMap() {
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava);
  return kFeatureMap.get();
}

}  // namespace

static int64_t JNI_ModalDialogFeatureMap_GetNativeMap(JNIEnv* env) {
  return reinterpret_cast<int64_t>(GetFeatureMap());
}

}  // namespace browser_ui

DEFINE_JNI(ModalDialogFeatureMap)
