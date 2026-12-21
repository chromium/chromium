// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/fake_modal_dialog_manager_bridge.h"

#include <vector>

#include "base/memory/ptr_util.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/android/window_android.h"
#include "ui/gfx/android/java_bitmap.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_javatest_jni_headers/FakeModalDialogManager_jni.h"

namespace ui {

// static.
std::unique_ptr<FakeModalDialogManagerBridge>
FakeModalDialogManagerBridge::CreateForTab(WindowAndroid* window,
                                           bool use_empty_java_presenter) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JFakeModalDialogManager> j_fake_manager =
      Java_FakeModalDialogManager_createForTab(env, use_empty_java_presenter);
  auto fake_manager = base::WrapUnique(
      new FakeModalDialogManagerBridge(j_fake_manager, window));
  // FakeModalDialogManager extends ModalDialogManager, and JNI mirror types
  // have a flat inheritance hierarchy.
  window->SetModalDialogManagerForTesting(
      std::move(j_fake_manager).As<JModalDialogManager>());
  return fake_manager;
}

FakeModalDialogManagerBridge::~FakeModalDialogManagerBridge() {
  Java_FakeModalDialogManager_destroy(jni_zero::AttachCurrentThread(),
                                      j_fake_manager_);
  window_->SetModalDialogManagerForTesting(nullptr);
}

void FakeModalDialogManagerBridge::ClickPositiveButton() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_FakeModalDialogManager_clickPositiveButton(env, j_fake_manager_);
}

void FakeModalDialogManagerBridge::ClickNegativeButton() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_FakeModalDialogManager_clickNegativeButton(env, j_fake_manager_);
}

void FakeModalDialogManagerBridge::ToggleCheckbox() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_FakeModalDialogManager_toggleCheckbox(env, j_fake_manager_);
}

bool FakeModalDialogManagerBridge::IsCheckboxChecked() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return static_cast<bool>(
      Java_FakeModalDialogManager_isCheckboxChecked(env, j_fake_manager_));
}

int FakeModalDialogManagerBridge::GetButtonStyles() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return Java_FakeModalDialogManager_getButtonStyles(env, j_fake_manager_);
}

std::vector<std::u16string>
FakeModalDialogManagerBridge::GetMessageParagraphs() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto java_paragraphs =
      Java_FakeModalDialogManager_getMessageParagraphs(env, j_fake_manager_);
  auto paragraphs = std::vector<std::u16string>();
  base::android::AppendJavaStringArrayToStringVector(
      env, java_paragraphs.As<JArray<jstring>>(), &paragraphs);
  return paragraphs;
}

void FakeModalDialogManagerBridge::ClickLinkInMessageParagraphs(int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_FakeModalDialogManager_clickLinkInMessageParagraphs(env, j_fake_manager_,
                                                           index);
}

std::vector<std::u16string> FakeModalDialogManagerBridge::GetMenuItemTexts() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto java_texts =
      Java_FakeModalDialogManager_getMenuItemTexts(env, j_fake_manager_);
  auto texts = std::vector<std::u16string>();
  base::android::AppendJavaStringArrayToStringVector(
      env, java_texts.As<JArray<jstring>>(), &texts);
  return texts;
}

void FakeModalDialogManagerBridge::ClickMenuItem(int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_FakeModalDialogManager_clickMenuItem(env, j_fake_manager_, index);
}

std::vector<SkBitmap> FakeModalDialogManagerBridge::GetMenuItemIcons() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jobjectArray> java_icons =
      Java_FakeModalDialogManager_getMenuItemIcons(env, j_fake_manager_);

  std::vector<SkBitmap> icons;
  if (java_icons) {
    int32_t len = java_icons.GetLength(env);
    icons.reserve(static_cast<size_t>(len));
    for (int32_t i = 0; i < len; ++i) {
      auto java_bitmap = java_icons.GetAs<JBitmap>(env, i);
      if (java_bitmap) {
        icons.push_back(
            gfx::CreateSkBitmapFromJavaBitmap(gfx::JavaBitmap(java_bitmap)));
      } else {
        icons.emplace_back();
      }
    }
  }
  return icons;
}

SkBitmap FakeModalDialogManagerBridge::GetTitleIcon() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JBitmap> java_bitmap =
      Java_FakeModalDialogManager_getTitleIcon(env, j_fake_manager_);
  if (java_bitmap.is_null()) {
    return SkBitmap();
  }
  return gfx::CreateSkBitmapFromJavaBitmap(gfx::JavaBitmap(java_bitmap));
}

bool FakeModalDialogManagerBridge::IsSuspend(
    ModalDialogManagerBridge::ModalDialogType dialog_type) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return static_cast<bool>(Java_FakeModalDialogManager_isSuspended(
      env, j_fake_manager_, static_cast<int>(dialog_type)));
}

void FakeModalDialogManagerBridge::DismissAllDialogs(int dismissal_cause) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_FakeModalDialogManager_dismissAllDialogs(env, j_fake_manager_,
                                                dismissal_cause);
}

// private.
FakeModalDialogManagerBridge::FakeModalDialogManagerBridge(
    jni_zero::JavaRef<JFakeModalDialogManager> j_fake_manager,
    WindowAndroid* window)
    : j_fake_manager_(j_fake_manager), window_(window) {}

}  // namespace ui

DEFINE_JNI(FakeModalDialogManager)
