// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/browser_controls_offset_tag_definitions.h"

#include "cc/input/android/offset_tag_android.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/browser_controls_offset_tag_constraints.h"
#include "ui/android/browser_controls_offset_tag_definitions.h"
#include "ui/android/ui_android_jni_headers/BrowserControlsOffsetTagConstraints_jni.h"
#include "ui/android/ui_android_jni_headers/BrowserControlsOffsetTagDefinitions_jni.h"
#include "ui/android/ui_android_jni_headers/OffsetTagConstraints_jni.h"

namespace {

viz::OffsetTagConstraints FromJavaOffsetTagConstraints(
    JNIEnv* env,
    jni_zero::JavaRef<JOffsetTagConstraints> joffset_tag_constraints) {
  if (!joffset_tag_constraints) {
    return viz::OffsetTagConstraints();
  }
  return viz::OffsetTagConstraints(
      joffset_tag_constraints->minX(env), joffset_tag_constraints->maxX(env),
      joffset_tag_constraints->minY(env), joffset_tag_constraints->maxY(env));
}

ui::BrowserControlsOffsetTagConstraints
FromJavaBrowserControlsOffsetTagConstraints(
    JNIEnv* env,
    jni_zero::JavaRef<JBrowserControlsOffsetTagConstraints>
        jbrowser_controls_offset_tag_constraints) {
  ui::BrowserControlsOffsetTagConstraints offset_tag_constraints;
  if (!jbrowser_controls_offset_tag_constraints) {
    return offset_tag_constraints;
  }

  jni_zero::ScopedJavaLocalRef<JOffsetTagConstraints>
      jtop_controls_constraints =
          jbrowser_controls_offset_tag_constraints->getTopControlsConstraints(
              env);
  viz::OffsetTagConstraints top_controls_constraints =
      FromJavaOffsetTagConstraints(env, jtop_controls_constraints);
  offset_tag_constraints.top_controls_constraints = top_controls_constraints;

  jni_zero::ScopedJavaLocalRef<JOffsetTagConstraints> jcontent_constraints =
      jbrowser_controls_offset_tag_constraints->getContentConstraints(env);
  viz::OffsetTagConstraints content_constraints =
      FromJavaOffsetTagConstraints(env, jcontent_constraints);
  offset_tag_constraints.content_constraints = content_constraints;

  jni_zero::ScopedJavaLocalRef<JOffsetTagConstraints>
      jbottom_controls_constraints = jbrowser_controls_offset_tag_constraints
                                         ->getBottomControlsConstraints(env);
  viz::OffsetTagConstraints bottom_controls_constraints =
      FromJavaOffsetTagConstraints(env, jbottom_controls_constraints);
  offset_tag_constraints.bottom_controls_constraints =
      bottom_controls_constraints;

  return offset_tag_constraints;
}

}  // namespace

namespace ui {

BrowserControlsOffsetTagDefinitions FromJavaBrowserControlsOffsetTagDefinitions(
    JNIEnv* env,
    jni_zero::JavaRef<JBrowserControlsOffsetTagDefinitions>
        jbrowser_controls_offset_tag_definitions) {
  BrowserControlsOffsetTagDefinitions offset_tag_definitions;
  if (!jbrowser_controls_offset_tag_definitions) {
    return offset_tag_definitions;
  }

  jni_zero::ScopedJavaLocalRef<JBrowserControlsOffsetTags> jtags =
      jbrowser_controls_offset_tag_definitions->getTags(env);
  cc::BrowserControlsOffsetTags tags =
      cc::android::FromJavaBrowserControlsOffsetTags(env, jtags);
  offset_tag_definitions.tags = tags;

  jni_zero::ScopedJavaLocalRef<JBrowserControlsOffsetTagConstraints>
      jconstraints =
          jbrowser_controls_offset_tag_definitions->getConstraints(env);
  BrowserControlsOffsetTagConstraints constraints =
      FromJavaBrowserControlsOffsetTagConstraints(env, jconstraints);
  offset_tag_definitions.constraints = constraints;

  return offset_tag_definitions;
}

}  // namespace ui

DEFINE_JNI(BrowserControlsOffsetTagConstraints)
DEFINE_JNI(BrowserControlsOffsetTagDefinitions)
DEFINE_JNI(OffsetTagConstraints)
