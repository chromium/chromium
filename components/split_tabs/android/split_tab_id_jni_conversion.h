// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SPLIT_TABS_ANDROID_SPLIT_TAB_ID_JNI_CONVERSION_H_
#define COMPONENTS_SPLIT_TABS_ANDROID_SPLIT_TAB_ID_JNI_CONVERSION_H_

#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tabs_jni_headers/SplitTabId_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

template <>
struct FromJniTrait<split_tabs::SplitTabId, JSplitTabId> {
  static split_tabs::SplitTabId Convert(JNIEnv* env,
                                        JavaRef<JSplitTabId> j_object);
};

template <>
struct ToJniTrait<JSplitTabId, split_tabs::SplitTabId> {
  static ScopedJavaLocalRef<JSplitTabId> Convert(
      JNIEnv* env,
      const split_tabs::SplitTabId& split_tab_id);
};

}  // namespace jni_zero

#endif  // COMPONENTS_SPLIT_TABS_ANDROID_SPLIT_TAB_ID_JNI_CONVERSION_H_
