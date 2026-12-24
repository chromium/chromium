// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/contextualsearch/native_contextual_search_context.h"

#include <string>

#include "base/android/jni_string.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "components/translate/core/common/translate_constants.h"
#include "components/translate/core/language_detection/language_detection_util.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/ContextualSearchContext_jni.h"

NativeContextualSearchContext::NativeContextualSearchContext() {
  bool use_snippet_as_subtitle =
      base::FeatureList::IsEnabled(chrome::android::kTouchToSearchCallout) &&
      chrome::android::kTouchToSearchCalloutSnippetAsSubtitle.Get();

  ContextualSearchContext::SetUseSnippetAsSubtitle(use_snippet_as_subtitle);
}

NativeContextualSearchContext::~NativeContextualSearchContext() = default;

base::WeakPtr<ContextualSearchContext>
NativeContextualSearchContext::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

// Java wrapper boilerplate

static jni_zero::JniUniquePtr<NativeContextualSearchContext>
JNI_ContextualSearchContext_Init() {
  return jni_zero::MakeUnique<NativeContextualSearchContext>();
}

DEFINE_JNI(ContextualSearchContext)
