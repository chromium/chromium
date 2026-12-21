// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/test_view_android_delegate.h"

#include "base/check.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_javatest_jni_headers/TestViewAndroidDelegate_jni.h"

namespace ui {

TestViewAndroidDelegate::TestViewAndroidDelegate() {}
TestViewAndroidDelegate::~TestViewAndroidDelegate() {}

void TestViewAndroidDelegate::SetupTestDelegate(ui::ViewAndroid* view_android) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto test_delegate = TestViewAndroidDelegateJni::create(env);
  // TestViewAndroidDelegate extends ViewAndroidDelegate, and JNI mirror types
  // have a flat inheritance hierarchy.
  view_android->SetDelegate(test_delegate.As<JViewAndroidDelegate>());
  j_delegate_.Reset(env, test_delegate);
}

void TestViewAndroidDelegate::InsetViewportBottom(int bottom) {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_TestViewAndroidDelegate_insetViewportBottom(env, j_delegate_, bottom);
}

int TestViewAndroidDelegate::GetLastCursorType() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return Java_TestViewAndroidDelegate_getLastCursorType(env, j_delegate_);
}

gfx::Size TestViewAndroidDelegate::GetLastCustomCursorSize() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return gfx::Size(
      Java_TestViewAndroidDelegate_getLastCustomCursorWidth(env, j_delegate_),
      Java_TestViewAndroidDelegate_getLastCustomCursorHeight(env, j_delegate_));
}

gfx::Point TestViewAndroidDelegate::GetLastCustomCursorHotspot() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return gfx::Point(Java_TestViewAndroidDelegate_getLastCustomCursorHotspotX(
                        env, j_delegate_),
                    Java_TestViewAndroidDelegate_getLastCustomCursorHotspotY(
                        env, j_delegate_));
}

int TestViewAndroidDelegate::GetSnapHintChangedCount() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return Java_TestViewAndroidDelegate_getSnapHintChangedCount(env, j_delegate_);
}

int TestViewAndroidDelegate::GetLastSnapHintAction() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return Java_TestViewAndroidDelegate_getLastSnapHintAction(env, j_delegate_);
}

float TestViewAndroidDelegate::GetLastSnapHintSlowness() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return Java_TestViewAndroidDelegate_getLastSnapHintSlowness(env, j_delegate_);
}

bool TestViewAndroidDelegate::GetLastSnapHintIsScrollEndOrInertial() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return Java_TestViewAndroidDelegate_getLastSnapHintIsScrollEndOrInertial(
      env, j_delegate_);
}

void TestViewAndroidDelegate::SetContainerLocation(
    const gfx::Point& window_location,
    const gfx::Point& screen_location) {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_TestViewAndroidDelegate_setContainerLocation(
      env, j_delegate_, window_location.x(), window_location.y(),
      screen_location.x(), screen_location.y());
}

void TestViewAndroidDelegate::ClearContainerView() {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_TestViewAndroidDelegate_clearContainerView(env, j_delegate_);
}

}  // namespace ui

DEFINE_JNI(TestViewAndroidDelegate)
