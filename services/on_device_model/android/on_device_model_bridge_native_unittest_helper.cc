// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/android/on_device_model_bridge_native_unittest_helper.h"

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "services/on_device_model/android/native_j_unittests_jni_headers/OnDeviceModelBridgeNativeUnitTestHelper_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace on_device_model {

OnDeviceModelBridgeNativeUnitTestHelper::
    OnDeviceModelBridgeNativeUnitTestHelper() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_ = OnDeviceModelBridgeNativeUnitTestHelperJni::create(env);
  settings_.Init(&java_helper_);
}

OnDeviceModelBridgeNativeUnitTestHelper::
    ~OnDeviceModelBridgeNativeUnitTestHelper() = default;

void OnDeviceModelBridgeNativeUnitTestHelper::SetDefaultAiCoreFactory() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  OnDeviceModelBridgeNativeUnitTestHelperJni::setDefaultAiCoreFactory(env);
}

void OnDeviceModelBridgeNativeUnitTestHelper::SetMockAiCoreFactory() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->setMockAiCoreFactory(env);
}

void OnDeviceModelBridgeNativeUnitTestHelper::VerifySessionParams(
    int index,
    optimization_guide::proto::ModelExecutionFeature feature,
    int top_k,
    float temperature) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->verifySessionParams(env, index, static_cast<int>(feature),
                                    top_k, temperature);
}

void OnDeviceModelBridgeNativeUnitTestHelper::VerifyGenerateOptions(
    int index,
    int max_output_tokens) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->verifyGenerateOptions(env, index, max_output_tokens);
}

void OnDeviceModelBridgeNativeUnitTestHelper::ResumeOnCompleteCallback() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->resumeOnCompleteCallback(env);
}

bool OnDeviceModelBridgeNativeUnitTestHelper::HasPendingTokenCount() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_helper_->hasPendingTokenCount(env);
}

void OnDeviceModelBridgeNativeUnitTestHelper::ResumeTokenCount() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->resumeTokenCount(env);
}

void OnDeviceModelBridgeNativeUnitTestHelper::VerifyDownloaderParams(
    optimization_guide::proto::ModelExecutionFeature feature,
    bool require_persistent_mode) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->verifyDownloaderParams(env, static_cast<int>(feature),
                                       require_persistent_mode);
}

void OnDeviceModelBridgeNativeUnitTestHelper::TriggerDownloaderOnUnavailable(
    ModelDownloaderAndroid::DownloadFailureReason reason) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->triggerDownloaderOnUnavailable(env, static_cast<int>(reason));
}

void OnDeviceModelBridgeNativeUnitTestHelper::TriggerDownloaderOnAvailable(
    const std::string& name,
    const std::string& version) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> j_name =
      base::android::ConvertUTF8ToJavaString(env, name);
  jni_zero::ScopedJavaLocalRef<jstring> j_version =
      base::android::ConvertUTF8ToJavaString(env, version);
  java_helper_->triggerDownloaderOnAvailable(env, j_name, j_version);
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerDestroyedDownloaderOnAvailable() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->triggerDestroyedDownloaderOnAvailable(env);
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerDownloaderOnDownloadProgress(int64_t downloaded_bytes,
                                        int64_t total_bytes) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->triggerDownloaderOnDownloadProgress(env, downloaded_bytes,
                                                    total_bytes);
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerDownloaderOnStatusCheckResult(
        ModelDownloaderAndroid::ModelStatus model_status) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->triggerDownloaderOnStatusCheckResult(
      env, static_cast<int>(model_status));
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerAllDownloadersOnStatusCheckResult(
        ModelDownloaderAndroid::ModelStatus model_status) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->triggerAllDownloadersOnStatusCheckResult(
      env, static_cast<int>(model_status));
}

int OnDeviceModelBridgeNativeUnitTestHelper::GetStatusCheckerCount() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_helper_->getStatusCheckerCount(env);
}

void OnDeviceModelBridgeNativeUnitTestHelper::UnInstallModel() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_helper_->unInstallModel(env);
}

OnDeviceModelBridgeNativeUnitTestSettings::
    OnDeviceModelBridgeNativeUnitTestSettings() = default;

OnDeviceModelBridgeNativeUnitTestSettings::
    ~OnDeviceModelBridgeNativeUnitTestSettings() = default;

void OnDeviceModelBridgeNativeUnitTestSettings::Init(
    jni_zero::ScopedJavaGlobalRef<JOnDeviceModelBridgeNativeUnitTestHelper>*
        java_helper) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_ = (*java_helper)->getMockAiCoreSettings(env);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetGenerateResult(
    BackendSessionImplAndroid::GenerateResult result) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_->setGenerateResult(env, static_cast<int>(result));
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetCompleteAsync(
    bool complete_async) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_->setCompleteAsync(env, complete_async);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetDelayTokenCount(
    bool delay_token_count) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_->setDelayTokenCount(env, delay_token_count);
}

void OnDeviceModelBridgeNativeUnitTestSettings::
    SetSessionCallbackOnDifferentThread(
        bool session_callback_on_different_thread) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_->setSessionCallbackOnDifferentThread(
      env, session_callback_on_different_thread);
}

void OnDeviceModelBridgeNativeUnitTestSettings::
    SetDownloaderCallbackOnDifferentThread(
        bool downloader_callback_on_different_thread) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_->setDownloaderCallbackOnDifferentThread(
      env, downloader_callback_on_different_thread);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetDefaultStatusCheckResult(
    std::optional<ModelDownloaderAndroid::ModelStatus> status) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_->setDefaultStatusCheckResult(
      env, status.has_value() ? static_cast<int>(*status) : -1);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetSizeInTokens(
    int size_in_tokens) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_settings_->setSizeInTokens(env, size_in_tokens);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetExecuteResult(
    const std::vector<std::string>& execute_result) {
  CHECK(java_settings_);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JArray<jstring>> j_string_result =
      base::android::ToJavaArrayOfStrings(env, execute_result);
  java_settings_->setExecuteResult(env, j_string_result);
}

}  // namespace on_device_model

DEFINE_JNI(OnDeviceModelBridgeNativeUnitTestHelper)
