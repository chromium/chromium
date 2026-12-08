// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/android/on_device_model_bridge_native_unittest_helper.h"

#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "services/on_device_model/android/native_j_unittests_jni_headers/OnDeviceModelBridgeNativeUnitTestHelper_jni.h"

namespace on_device_model {

OnDeviceModelBridgeNativeUnitTestHelper::
    OnDeviceModelBridgeNativeUnitTestHelper() {
  JNIEnv* env = base::android::AttachCurrentThread();
  java_helper_ = Java_OnDeviceModelBridgeNativeUnitTestHelper_create(env);
  settings_.Init(&java_helper_);
}

OnDeviceModelBridgeNativeUnitTestHelper::
    ~OnDeviceModelBridgeNativeUnitTestHelper() = default;

void OnDeviceModelBridgeNativeUnitTestHelper::SetDefaultAiCoreFactory() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_setDefaultAiCoreFactory(env);
}

void OnDeviceModelBridgeNativeUnitTestHelper::SetMockAiCoreFactory() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_setMockAiCoreFactory(
      env, java_helper_);
}

void OnDeviceModelBridgeNativeUnitTestHelper::VerifySessionParams(
    int index,
    optimization_guide::proto::ModelExecutionFeature feature,
    int top_k,
    float temperature) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_verifySessionParams(
      env, java_helper_, index, static_cast<int>(feature), top_k, temperature);
}

void OnDeviceModelBridgeNativeUnitTestHelper::VerifyGenerateOptions(
    int index,
    int max_output_tokens) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_verifyGenerateOptions(
      env, java_helper_, index, max_output_tokens);
}

void OnDeviceModelBridgeNativeUnitTestHelper::ResumeOnCompleteCallback() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_resumeOnCompleteCallback(
      env, java_helper_);
}

bool OnDeviceModelBridgeNativeUnitTestHelper::HasPendingTokenCount() {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_OnDeviceModelBridgeNativeUnitTestHelper_hasPendingTokenCount(
      env, java_helper_);
}

void OnDeviceModelBridgeNativeUnitTestHelper::ResumeTokenCount() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_resumeTokenCount(env,
                                                                java_helper_);
}

void OnDeviceModelBridgeNativeUnitTestHelper::VerifyDownloaderParams(
    optimization_guide::proto::ModelExecutionFeature feature,
    bool require_persistent_mode) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_verifyDownloaderParams(
      env, java_helper_, static_cast<int>(feature), require_persistent_mode);
}

void OnDeviceModelBridgeNativeUnitTestHelper::TriggerDownloaderOnUnavailable(
    ModelDownloaderAndroid::DownloadFailureReason reason) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_triggerDownloaderOnUnavailable(
      env, java_helper_, static_cast<int>(reason));
}

void OnDeviceModelBridgeNativeUnitTestHelper::TriggerDownloaderOnAvailable(
    const std::string& name,
    const std::string& version) {
  JNIEnv* env = base::android::AttachCurrentThread();
  base::android::ScopedJavaLocalRef<jstring> j_name =
      base::android::ConvertUTF8ToJavaString(env, name);
  base::android::ScopedJavaLocalRef<jstring> j_version =
      base::android::ConvertUTF8ToJavaString(env, version);
  Java_OnDeviceModelBridgeNativeUnitTestHelper_triggerDownloaderOnAvailable(
      env, java_helper_, j_name, j_version);
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerDestroyedDownloaderOnAvailable() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_triggerDestroyedDownloaderOnAvailable(
      env, java_helper_);
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerDownloaderOnDownloadProgress(int64_t downloaded_bytes,
                                        int64_t total_bytes) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_triggerDownloaderOnDownloadProgress(
      env, java_helper_, downloaded_bytes, total_bytes);
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerDownloaderOnStatusCheckResult(
        ModelDownloaderAndroid::ModelStatus model_status) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_triggerDownloaderOnStatusCheckResult(
      env, java_helper_, static_cast<int>(model_status));
}

void OnDeviceModelBridgeNativeUnitTestHelper::
    TriggerAllDownloadersOnStatusCheckResult(
        ModelDownloaderAndroid::ModelStatus model_status) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_triggerAllDownloadersOnStatusCheckResult(
      env, java_helper_, static_cast<int>(model_status));
}

int OnDeviceModelBridgeNativeUnitTestHelper::GetStatusCheckerCount() {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_OnDeviceModelBridgeNativeUnitTestHelper_getStatusCheckerCount(
      env, java_helper_);
}

void OnDeviceModelBridgeNativeUnitTestHelper::UnInstallModel() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_OnDeviceModelBridgeNativeUnitTestHelper_unInstallModel(env,
                                                              java_helper_);
}

OnDeviceModelBridgeNativeUnitTestSettings::
    OnDeviceModelBridgeNativeUnitTestSettings() = default;

OnDeviceModelBridgeNativeUnitTestSettings::
    ~OnDeviceModelBridgeNativeUnitTestSettings() = default;

void OnDeviceModelBridgeNativeUnitTestSettings::Init(
    base::android::ScopedJavaGlobalRef<jobject>* java_helper) {
  JNIEnv* env = base::android::AttachCurrentThread();
  java_settings_ =
      Java_OnDeviceModelBridgeNativeUnitTestHelper_getMockAiCoreSettings(
          env, *java_helper);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetGenerateResult(
    BackendSessionImplAndroid::GenerateResult result) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_MockAiCoreSettings_setGenerateResult(env, java_settings_,
                                            static_cast<int>(result));
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetCompleteAsync(
    bool complete_async) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_MockAiCoreSettings_setCompleteAsync(env, java_settings_, complete_async);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetDelayTokenCount(
    bool delay_token_count) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_MockAiCoreSettings_setDelayTokenCount(env, java_settings_,
                                             delay_token_count);
}

void OnDeviceModelBridgeNativeUnitTestSettings::
    SetSessionCallbackOnDifferentThread(
        bool session_callback_on_different_thread) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_MockAiCoreSettings_setSessionCallbackOnDifferentThread(
      env, java_settings_, session_callback_on_different_thread);
}

void OnDeviceModelBridgeNativeUnitTestSettings::
    SetDownloaderCallbackOnDifferentThread(
        bool downloader_callback_on_different_thread) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_MockAiCoreSettings_setDownloaderCallbackOnDifferentThread(
      env, java_settings_, downloader_callback_on_different_thread);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetDefaultStatusCheckResult(
    std::optional<ModelDownloaderAndroid::ModelStatus> status) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_MockAiCoreSettings_setDefaultStatusCheckResult(
      env, java_settings_, status.has_value() ? static_cast<int>(*status) : -1);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetSizeInTokens(
    int size_in_tokens) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_MockAiCoreSettings_setSizeInTokens(env, java_settings_, size_in_tokens);
}

void OnDeviceModelBridgeNativeUnitTestSettings::SetExecuteResult(
    const std::vector<std::string>& execute_result) {
  CHECK(java_settings_);
  JNIEnv* env = base::android::AttachCurrentThread();
  base::android::ScopedJavaLocalRef<jobjectArray> j_string_result =
      base::android::ToJavaArrayOfStrings(env, execute_result);
  Java_MockAiCoreSettings_setExecuteResult(env, java_settings_,
                                           j_string_result);
}

}  // namespace on_device_model

DEFINE_JNI(OnDeviceModelBridgeNativeUnitTestHelper)
