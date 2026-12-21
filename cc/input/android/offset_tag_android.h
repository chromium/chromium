// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_INPUT_ANDROID_OFFSET_TAG_ANDROID_H_
#define CC_INPUT_ANDROID_OFFSET_TAG_ANDROID_H_

#include "cc/cc_export.h"
#include "cc/cc_jni_headers/BrowserControlsOffsetTagModifications_shared_jni.h"
#include "cc/cc_jni_headers/BrowserControlsOffsetTags_shared_jni.h"
#include "cc/cc_jni_headers/OffsetTag_shared_jni.h"
#include "cc/input/browser_controls_offset_tag_modifications.h"
#include "cc/input/browser_controls_offset_tags.h"
#include "components/viz/common/quads/offset_tag.h"
#include "third_party/jni_zero/jni_zero.h"

namespace cc::android {

CC_EXPORT viz::OffsetTag FromJavaOffsetTag(
    JNIEnv* env,
    jni_zero::JavaRef<JOffsetTag> joffset_tag);

CC_EXPORT BrowserControlsOffsetTags
FromJavaBrowserControlsOffsetTags(JNIEnv* env,
                                  jni_zero::JavaRef<JBrowserControlsOffsetTags>
                                      jbrowser_controls_offset_tags);

CC_EXPORT BrowserControlsOffsetTagModifications
FromJavaBrowserControlsOffsetTagModifications(
    JNIEnv* env,
    jni_zero::JavaRef<JBrowserControlsOffsetTagModifications>
        jbrowser_controls_offset_tag_modifications);

}  // namespace cc::android

namespace jni_zero {

template <>
struct FromJniTrait<viz::OffsetTag, JOffsetTag> {
  static viz::OffsetTag Convert(JNIEnv* env, JavaRef<JOffsetTag> j_obj) {
    return cc::android::FromJavaOffsetTag(env, j_obj);
  }
};

}  // namespace jni_zero

#endif  // CC_INPUT_ANDROID_OFFSET_TAG_ANDROID_H_
