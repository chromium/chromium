// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/android/glic_helper_android.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "base/android/callback_android.h"
#include "base/auto_reset.h"
#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/profiles/profile.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/glic/android/jni_headers/GlicHelper_jni.h"

namespace glic {

namespace {

constexpr char kRecordAudioPermission[] = "android.permission.RECORD_AUDIO";
constexpr char kCameraPermission[] = "android.permission.CAMERA";

std::optional<bool> g_window_visible_override_for_testing;
std::optional<AndroidEntryPoint> g_android_entry_point_override_for_testing;

}  // namespace

bool CanActuateInBackground() {
  return Java_GlicHelper_canActuateInBackground(
      jni_zero::AttachCurrentThread());
}

bool IsWindowVisible(ui::WindowAndroid* window_android) {
  if (g_window_visible_override_for_testing.has_value()) {
    CHECK_IS_TEST();
    return *g_window_visible_override_for_testing;
  }
  if (!window_android) {
    return false;
  }
  return Java_GlicHelper_isWindowVisible(jni_zero::AttachCurrentThread(),
                                         window_android);
}

base::AutoReset<std::optional<bool>> SetWindowVisibleForTesting(bool visible) {
  CHECK_IS_TEST();
  return base::AutoReset<std::optional<bool>>(
      &g_window_visible_override_for_testing, visible);
}

AndroidEntryPoint GetAndroidEntryPoint(Profile& profile) {
  if (g_android_entry_point_override_for_testing.has_value()) {
    CHECK_IS_TEST();
    return *g_android_entry_point_override_for_testing;
  }
  return static_cast<AndroidEntryPoint>(Java_GlicHelper_getAndroidEntryPoint(
      jni_zero::AttachCurrentThread(), &profile));
}

base::AutoReset<std::optional<AndroidEntryPoint>>
SetAndroidEntryPointForTesting(AndroidEntryPoint entry_point) {
  CHECK_IS_TEST();
  return base::AutoReset<std::optional<AndroidEntryPoint>>(
      &g_android_entry_point_override_for_testing, entry_point);
}

void MicPermissionUi::ShowMicPermissionDialog(
    ui::WindowAndroid* window_android,
    base::OnceCallback<void(bool)> callback) {
  if (window_android && window_android->GetJavaObject()) {
    Java_GlicHelper_showMicPermissionDialog(jni_zero::AttachCurrentThread(),
                                            window_android->GetJavaObject(),
                                            std::move(callback));
  } else {
    std::move(callback).Run(false);
  }
}

bool MicPermissionUi::HasMicOsPermission(ui::WindowAndroid* window_android) {
  return window_android &&
         window_android->HasPermission(kRecordAudioPermission);
}

void MicPermissionUi::RequestMicOsPermission(
    ui::WindowAndroid* window_android,
    base::OnceCallback<void(bool)> callback) {
  if (window_android && window_android->GetJavaObject()) {
    Java_GlicHelper_requestMicOsPermission(jni_zero::AttachCurrentThread(),
                                           window_android->GetJavaObject(),
                                           std::move(callback));
  } else {
    std::move(callback).Run(false);
  }
}

void MicPermissionUi::ShowMicDisabledSnackbar(
    ui::WindowAndroid* window_android) {
  if (window_android && window_android->GetJavaObject()) {
    Java_GlicHelper_showMicDisabledSnackbar(jni_zero::AttachCurrentThread(),
                                            window_android->GetJavaObject());
  }
}

void MicPermissionUi::ShowCameraPermissionDialog(
    ui::WindowAndroid* window_android,
    base::OnceCallback<void(CameraDialogResult)> callback) {
  if (window_android && window_android->GetJavaObject()) {
    Java_GlicHelper_showCameraPermissionDialog(
        jni_zero::AttachCurrentThread(), window_android->GetJavaObject(),
        base::BindOnce(
            [](base::OnceCallback<void(CameraDialogResult)> callback,
               int32_t result) {
              std::move(callback).Run(static_cast<CameraDialogResult>(result));
            },
            std::move(callback)));
  } else {
    std::move(callback).Run(CameraDialogResult::kDismissed);
  }
}

bool MicPermissionUi::HasCameraOsPermission(ui::WindowAndroid* window_android) {
  return window_android && window_android->HasPermission(kCameraPermission);
}

bool MicPermissionUi::CanRequestCameraOsPermission(
    ui::WindowAndroid* window_android) {
  return window_android &&
         window_android->CanRequestPermission(kCameraPermission);
}

void MicPermissionUi::RequestCameraOsPermission(
    ui::WindowAndroid* window_android,
    base::OnceCallback<void(bool)> callback) {
  if (window_android && window_android->GetJavaObject()) {
    Java_GlicHelper_requestCameraOsPermission(jni_zero::AttachCurrentThread(),
                                              window_android->GetJavaObject(),
                                              std::move(callback));
  } else {
    std::move(callback).Run(false);
  }
}

void MicPermissionUi::ShowCameraDisabledSnackbar(
    ui::WindowAndroid* window_android,
    bool open_glic_settings) {
  if (window_android && window_android->GetJavaObject()) {
    Java_GlicHelper_showCameraDisabledSnackbar(jni_zero::AttachCurrentThread(),
                                               window_android->GetJavaObject(),
                                               open_glic_settings);
  }
}

}  // namespace glic
