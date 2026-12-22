// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/split_tabs/android/split_tab_visual_data_jni_conversion.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/split_tabs/split_tabs_jni_headers/SplitTabVisualData_jni.h"

namespace jni_zero {

split_tabs::SplitTabVisualData
FromJniTrait<split_tabs::SplitTabVisualData, JSplitTabVisualData>::Convert(
    JNIEnv* env,
    JavaRef<JSplitTabVisualData> j_object) {
  split_tabs::SplitTabLayout split_layout = j_object->getSplitLayout(env);
  double split_ratio = j_object->getSplitRatio(env);
  return split_tabs::SplitTabVisualData(split_layout, split_ratio);
}

ScopedJavaLocalRef<JSplitTabVisualData>
ToJniTrait<JSplitTabVisualData, split_tabs::SplitTabVisualData>::Convert(
    JNIEnv* env,
    const split_tabs::SplitTabVisualData& visual_data) {
  return SplitTabVisualDataJni::New(env, visual_data.split_layout(),
                                    visual_data.split_ratio());
}

}  // namespace jni_zero
