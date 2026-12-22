// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/messages/android/message_wrapper.h"

#include <string>

#include "base/android/jni_string.h"
#include "base/logging.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/android/java_bitmap.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/messages/android/jni_headers/MessageWrapper_jni.h"

namespace messages {

MessageWrapper::MessageWrapper(MessageIdentifier message_identifier)
    : MessageWrapper(message_identifier,
                     base::NullCallback(),
                     base::NullCallback()) {}

MessageWrapper::MessageWrapper(MessageIdentifier message_identifier,
                               base::OnceClosure action_callback,
                               DismissCallback dismiss_callback)
    : action_callback_(std::move(action_callback)),
      dismiss_callback_(std::move(dismiss_callback)),
      is_in_queue_(false) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_ = MessageWrapperJni::create(
      env, jni_zero::MakeRaw(this), static_cast<int>(message_identifier));
}

MessageWrapper::~MessageWrapper() {
  CHECK(!is_in_queue_);
  if (java_message_wrapper_) {
    // Clear the native pointer on the Java side in case the Java object
    // outlives the C++ object, such as message_wrapper is created but never
    // enqueued.
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_message_wrapper_->clearNativePtr(env);
  }
}

std::u16string MessageWrapper::GetTitle() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jtitle =
      java_message_wrapper_->getTitle(env);
  return jtitle.is_null() ? std::u16string()
                          : base::android::ConvertJavaStringToUTF16(jtitle);
}

void MessageWrapper::SetTitle(const std::u16string& title) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jtitle =
      base::android::ConvertUTF16ToJavaString(env, title);
  java_message_wrapper_->setTitle(env, jtitle);
}

std::u16string MessageWrapper::GetDescription() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jdescription =
      java_message_wrapper_->getDescription(env);
  return jdescription.is_null()
             ? std::u16string()
             : base::android::ConvertJavaStringToUTF16(jdescription);
}

void MessageWrapper::SetDescription(const std::u16string& description) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jdescription =
      base::android::ConvertUTF16ToJavaString(env, description);
  // String implements CharSequence, but JNI mirror types have a flat hierarchy.
  java_message_wrapper_->setDescription(env, jdescription.As<JCharSequence>());
}

int MessageWrapper::GetDescriptionMaxLines() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_message_wrapper_->getDescriptionMaxLines(env);
}

void MessageWrapper::SetDescriptionMaxLines(int max_lines) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setDescriptionMaxLines(env, max_lines);
}

std::u16string MessageWrapper::GetPrimaryButtonText() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jprimary_button_text =
      java_message_wrapper_->getPrimaryButtonText(env);
  return jprimary_button_text.is_null()
             ? std::u16string()
             : base::android::ConvertJavaStringToUTF16(jprimary_button_text);
}

void MessageWrapper::SetPrimaryButtonText(
    const std::u16string& primary_button_text) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jprimary_button_text =
      base::android::ConvertUTF16ToJavaString(env, primary_button_text);
  java_message_wrapper_->setPrimaryButtonText(env, jprimary_button_text);
}

int MessageWrapper::GetPrimaryButtonTextMaxLines() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_message_wrapper_->getPrimaryButtonTextMaxLines(env);
}

void MessageWrapper::SetPrimaryButtonTextMaxLines(int max_lines) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setPrimaryButtonTextMaxLines(env, max_lines);
}

PrimaryWidgetAppearance MessageWrapper::GetPrimaryWidgetAppearance() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return static_cast<PrimaryWidgetAppearance>(
      java_message_wrapper_->getPrimaryWidgetAppearance(env));
}

void MessageWrapper::SetPrimaryWidgetAppearance(
    PrimaryWidgetAppearance appearance) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setPrimaryWidgetAppearance(
      env, static_cast<int>(appearance));
}

std::u16string MessageWrapper::GetSecondaryButtonMenuText() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jsecondary_button_menu_text =
      java_message_wrapper_->getSecondaryButtonMenuText(env);
  return jsecondary_button_menu_text.is_null()
             ? std::u16string()
             : base::android::ConvertJavaStringToUTF16(
                   jsecondary_button_menu_text);
}

void MessageWrapper::SetSecondaryButtonMenuText(
    const std::u16string& secondary_button_menu_text) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jsecondary_button_menu_text =
      base::android::ConvertUTF16ToJavaString(env, secondary_button_menu_text);
  java_message_wrapper_->setSecondaryButtonMenuText(
      env, jsecondary_button_menu_text);
}

std::u16string MessageWrapper::GetSecondaryIconContentDescription() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jsecondary_icon_content_description =
      java_message_wrapper_->getSecondaryIconContentDescription(env);
  return jsecondary_icon_content_description.is_null()
             ? std::u16string()
             : base::android::ConvertJavaStringToUTF16(
                   jsecondary_icon_content_description);
}

void MessageWrapper::SetSecondaryIconContentDescription(
    const std::u16string& secondary_icon_content_description) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jsecondary_icon_content_description =
      base::android::ConvertUTF16ToJavaString(
          env, secondary_icon_content_description);
  java_message_wrapper_->setSecondaryIconContentDescription(
      env, jsecondary_icon_content_description);
}

void MessageWrapper::SetSecondaryMenuMaxSize(SecondaryMenuMaxSize max_size) {
  secondary_menu_max_size_ = max_size;
}

void MessageWrapper::AddSecondaryMenuItem(int item_id,
                                          int resource_id,
                                          const std::u16string& item_text) {
  DCHECK(!secondary_menu_item_selected_callback_.is_null());
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jitem_text =
      base::android::ConvertUTF16ToJavaString(env, item_text);
  java_message_wrapper_->addSecondaryMenuItem(env, item_id, resource_id,
                                              jitem_text);
}

void MessageWrapper::AddSecondaryMenuItem(
    int item_id,
    int resource_id,
    const std::u16string& item_text,
    const std::u16string& item_description) {
  DCHECK(secondary_menu_item_selected_callback_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jitem_text =
      base::android::ConvertUTF16ToJavaString(env, item_text);
  jni_zero::ScopedJavaLocalRef<jstring> jitem_desc =
      base::android::ConvertUTF16ToJavaString(env, item_description);
  java_message_wrapper_->addSecondaryMenuItem(env, item_id, resource_id,
                                              jitem_text, jitem_desc);
}

void MessageWrapper::ClearSecondaryMenuItems() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->clearSecondaryMenuItems(env);
}

void MessageWrapper::AddSecondaryMenuItemDivider() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->addSecondaryMenuItemDivider(env);
}

int MessageWrapper::GetIconResourceId() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_message_wrapper_->getIconResourceId(env);
}

void MessageWrapper::SetIconResourceId(int resource_id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setIconResourceId(env, resource_id);
}

bool MessageWrapper::IsValidIcon() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_message_wrapper_->isValidIcon(env);
}

void MessageWrapper::SetIcon(const SkBitmap& icon) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JBitmap> java_bitmap =
      gfx::ConvertToJavaBitmap(icon);
  java_message_wrapper_->setIcon(env, java_bitmap);
}

void MessageWrapper::EnableLargeIcon(bool enabled) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setLargeIcon(env, enabled);
}

void MessageWrapper::SetIconRoundedCornerRadius(int radius) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setIconRoundedCornerRadius(env, radius);
}

void MessageWrapper::DisableIconTint() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->disableIconTint(env);
}

int MessageWrapper::GetSecondaryIconResourceId() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_message_wrapper_->getSecondaryIconResourceId(env);
}

void MessageWrapper::SetSecondaryIconResourceId(int resource_id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setSecondaryIconResourceId(env, resource_id);
}

void MessageWrapper::SetSecondaryActionCallback(
    base::RepeatingClosure callback) {
  secondary_action_callback_ = std::move(callback);
}

void MessageWrapper::SetSecondaryMenuItemSelectedCallback(
    base::RepeatingCallback<void(int)> callback) {
  secondary_menu_item_selected_callback_ = std::move(callback);
}

void MessageWrapper::SetDuration(int64_t customDuration) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->setDuration(env, customDuration);
}

void MessageWrapper::SetActionClick(base::OnceClosure callback) {
  action_callback_ = std::move(callback);
}

void MessageWrapper::SetDismissCallback(DismissCallback callback) {
  dismiss_callback_ = std::move(callback);
}

void MessageWrapper::HandleActionClick() {
  if (!action_callback_.is_null())
    std::move(action_callback_).Run();
}

void MessageWrapper::HandleSecondaryActionClick() {
  if (!secondary_action_callback_.is_null())
    secondary_action_callback_.Run();
}

void MessageWrapper::HandleSecondaryMenuItemSelected(int item_id) {
  if (!secondary_menu_item_selected_callback_.is_null())
    secondary_menu_item_selected_callback_.Run(item_id);
}

void MessageWrapper::HandleDismissCallback(JNIEnv* env, int dismiss_reason) {
  // Make sure message dismissed callback is called exactly once.
  is_in_queue_ = false;
  java_message_wrapper_->clearNativePtr(env);
  if (!dismiss_callback_.is_null())
    std::move(dismiss_callback_)
        .Run(static_cast<DismissReason>(dismiss_reason));
  // Dismiss callback typically deletes the instance of MessageWrapper,
  // invalidating |this| pointer. Don't call any methods after dismiss_callback_
  // is invoked.
}

jni_zero::JavaRef<JMessageWrapper> MessageWrapper::GetJavaMessageWrapper()
    const {
  return java_message_wrapper_;
}

void MessageWrapper::SetMessageEnqueued(
    jni_zero::JavaRef<JWindowAndroid> java_window_android) {
  is_in_queue_ = true;
  java_window_android_ = java_window_android;
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_message_wrapper_->initializeSecondaryMenu(
      env, java_window_android_, static_cast<int>(secondary_menu_max_size_));
}

const SkBitmap MessageWrapper::GetIconBitmap() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JBitmap> bitmap =
      java_message_wrapper_->getIconBitmap(env);
  gfx::JavaBitmap java_bitmap_lock(bitmap);
  return gfx::CreateSkBitmapFromJavaBitmap(java_bitmap_lock);
}

}  // namespace messages

DEFINE_JNI(MessageWrapper)
