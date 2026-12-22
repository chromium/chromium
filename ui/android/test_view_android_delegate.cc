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
  j_delegate_->insetViewportBottom(env, bottom);
}

int TestViewAndroidDelegate::GetLastCursorType() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_delegate_->getLastCursorType(env);
}

gfx::Size TestViewAndroidDelegate::GetLastCustomCursorSize() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return gfx::Size(j_delegate_->getLastCustomCursorWidth(env),
                   j_delegate_->getLastCustomCursorHeight(env));
}

gfx::Point TestViewAndroidDelegate::GetLastCustomCursorHotspot() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return gfx::Point(j_delegate_->getLastCustomCursorHotspotX(env),
                    j_delegate_->getLastCustomCursorHotspotY(env));
}

int TestViewAndroidDelegate::GetSnapHintChangedCount() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_delegate_->getSnapHintChangedCount(env);
}

int TestViewAndroidDelegate::GetLastSnapHintAction() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_delegate_->getLastSnapHintAction(env);
}

float TestViewAndroidDelegate::GetLastSnapHintSlowness() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_delegate_->getLastSnapHintSlowness(env);
}

bool TestViewAndroidDelegate::GetLastSnapHintIsScrollEndOrInertial() const {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_delegate_->getLastSnapHintIsScrollEndOrInertial(env);
}

void TestViewAndroidDelegate::SetContainerLocation(
    const gfx::Point& window_location,
    const gfx::Point& screen_location) {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_delegate_->setContainerLocation(env, window_location.x(),
                                    window_location.y(), screen_location.x(),
                                    screen_location.y());
}

void TestViewAndroidDelegate::ClearContainerView() {
  CHECK(j_delegate_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_delegate_->clearContainerView(env);
}

}  // namespace ui

DEFINE_JNI(TestViewAndroidDelegate)
