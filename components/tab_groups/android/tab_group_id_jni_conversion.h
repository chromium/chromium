// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TAB_GROUPS_ANDROID_TAB_GROUP_ID_JNI_CONVERSION_H_
#define COMPONENTS_TAB_GROUPS_ANDROID_TAB_GROUP_ID_JNI_CONVERSION_H_

#include "base/component_export.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_groups_jni_headers/TabGroupId_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

template <>
struct COMPONENT_EXPORT(TAB_GROUPS)
    FromJniTrait<tab_groups::TabGroupId, JTabGroupId> {
  static tab_groups::TabGroupId Convert(JNIEnv* env,
                                        JavaRef<JTabGroupId> j_object);
};

template <>
struct COMPONENT_EXPORT(TAB_GROUPS)
    ToJniTrait<JTabGroupId, tab_groups::TabGroupId> {
  static ScopedJavaLocalRef<JTabGroupId> Convert(
      JNIEnv* env,
      const tab_groups::TabGroupId& tab_group_id);
};

}  // namespace jni_zero

#endif  // COMPONENTS_TAB_GROUPS_ANDROID_TAB_GROUP_ID_JNI_CONVERSION_H_
