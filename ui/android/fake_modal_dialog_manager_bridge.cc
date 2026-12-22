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
      FakeModalDialogManagerJni::createForTab(env, use_empty_java_presenter);
  auto fake_manager = base::WrapUnique(
      new FakeModalDialogManagerBridge(j_fake_manager, window));
  // FakeModalDialogManager extends ModalDialogManager, and JNI mirror types
  // have a flat inheritance hierarchy.
  window->SetModalDialogManagerForTesting(
      std::move(j_fake_manager).As<JModalDialogManager>());
  return fake_manager;
}

FakeModalDialogManagerBridge::~FakeModalDialogManagerBridge() {
  j_fake_manager_->destroy(jni_zero::AttachCurrentThread());
  window_->SetModalDialogManagerForTesting(nullptr);
}

void FakeModalDialogManagerBridge::ClickPositiveButton() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_fake_manager_->clickPositiveButton(env);
}

void FakeModalDialogManagerBridge::ClickNegativeButton() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_fake_manager_->clickNegativeButton(env);
}

void FakeModalDialogManagerBridge::ToggleCheckbox() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_fake_manager_->toggleCheckbox(env);
}

bool FakeModalDialogManagerBridge::IsCheckboxChecked() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_fake_manager_->isCheckboxChecked(env);
}

int FakeModalDialogManagerBridge::GetButtonStyles() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_fake_manager_->getButtonStyles(env);
}

std::vector<std::u16string>
FakeModalDialogManagerBridge::GetMessageParagraphs() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto java_paragraphs = j_fake_manager_->getMessageParagraphs(env);
  auto paragraphs = std::vector<std::u16string>();
  base::android::AppendJavaStringArrayToStringVector(env, java_paragraphs,
                                                     &paragraphs);
  return paragraphs;
}

void FakeModalDialogManagerBridge::ClickLinkInMessageParagraphs(int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_fake_manager_->clickLinkInMessageParagraphs(env, index);
}

std::vector<std::u16string> FakeModalDialogManagerBridge::GetMenuItemTexts() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto java_texts = j_fake_manager_->getMenuItemTexts(env);
  auto texts = std::vector<std::u16string>();
  base::android::AppendJavaStringArrayToStringVector(env, java_texts, &texts);
  return texts;
}

void FakeModalDialogManagerBridge::ClickMenuItem(int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_fake_manager_->clickMenuItem(env, index);
}

std::vector<SkBitmap> FakeModalDialogManagerBridge::GetMenuItemIcons() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JArray<JBitmap>> java_icons =
      j_fake_manager_->getMenuItemIcons(env);

  std::vector<SkBitmap> icons;
  if (java_icons) {
    int32_t len = java_icons.GetLength(env);
    icons.reserve(static_cast<size_t>(len));
    for (int32_t i = 0; i < len; ++i) {
      auto java_bitmap = java_icons.Get(env, i);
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
      j_fake_manager_->getTitleIcon(env);
  if (java_bitmap.is_null()) {
    return SkBitmap();
  }
  return gfx::CreateSkBitmapFromJavaBitmap(gfx::JavaBitmap(java_bitmap));
}

bool FakeModalDialogManagerBridge::IsSuspend(
    ModalDialogManagerBridge::ModalDialogType dialog_type) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return j_fake_manager_->isSuspended(env, static_cast<int>(dialog_type));
}

void FakeModalDialogManagerBridge::DismissAllDialogs(int dismissal_cause) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_fake_manager_->dismissAllDialogs(env, dismissal_cause);
}

// private.
FakeModalDialogManagerBridge::FakeModalDialogManagerBridge(
    jni_zero::JavaRef<JFakeModalDialogManager> j_fake_manager,
    WindowAndroid* window)
    : j_fake_manager_(j_fake_manager), window_(window) {}

}  // namespace ui

DEFINE_JNI(FakeModalDialogManager)
