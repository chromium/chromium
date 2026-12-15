// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_ANDROID_GLIC_HELPER_ANDROID_H_
#define CHROME_BROWSER_GLIC_ANDROID_GLIC_HELPER_ANDROID_H_

#include <cstdint>
#include <optional>

#include "base/auto_reset.h"
#include "base/functional/callback.h"

class Profile;

namespace ui {
class WindowAndroid;
}

namespace glic {

// Returns whether this device can run a Glic task in the background, i.e.
// `ActorUtils#isBackgroundActuationEnabled()`, which also requires Actor
// notifications while the require-notifications param is set (the default).
// Makes a JNI call and NotificationManager binder calls, so cache the result.
bool CanActuateInBackground();

// Returns whether `window_android` is backed by a visible, non-finishing,
// non-Picture-in-Picture Android Activity. `window_android` may be null (in
// which case this returns false) and is not retained.
bool IsWindowVisible(ui::WindowAndroid* window_android);

// Overrides `IsWindowVisible()` for the lifetime of the returned
// `base::AutoReset`.
[[nodiscard]] base::AutoReset<std::optional<bool>> SetWindowVisibleForTesting(
    bool visible);

// Active Android UI entry point for an eligible, post-FRE Glic profile.
// A Java counterpart will be generated for this enum.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.glic
enum class AndroidEntryPoint : int32_t {
  kThreeDotOnly = 0,
  kBottomBar = 1,
  kTabstrip = 2,
  kAdaptiveToolbar = 3,
};

// Returns the active Android Glic UI entry point for `profile`. `profile` is
// not retained.
AndroidEntryPoint GetAndroidEntryPoint(Profile& profile);

// Overrides `GetAndroidEntryPoint()` for the lifetime of the returned
// `base::AutoReset`.
[[nodiscard]] base::AutoReset<std::optional<AndroidEntryPoint>>
SetAndroidEntryPointForTesting(AndroidEntryPoint entry_point);

// Result of Chrome's camera dialog for Glic.
// A Java counterpart will be generated for this enum.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.glic
enum class CameraDialogResult : int32_t {
  // The user tapped "Allow".
  kAllowed = 0,
  // The user tapped "Don't allow".
  kDeclined = 1,
  // The dialog couldn't be shown, or was closed some other way (e.g. Back).
  kDismissed = 2,
};

// Android microphone and camera permission UI for Glic. Owned by
// GlicKeyedService, and can be overridden in tests. Callbacks may run after the
// caller is gone, so bind them to a WeakPtr.
class MicPermissionUi {
 public:
  MicPermissionUi() = default;
  MicPermissionUi(const MicPermissionUi&) = delete;
  MicPermissionUi& operator=(const MicPermissionUi&) = delete;
  virtual ~MicPermissionUi() = default;

  // Shows Chrome's dialog asking to let Gemini use the microphone. Runs
  // `callback` with whether the user allowed it.
  virtual void ShowMicPermissionDialog(ui::WindowAndroid* window_android,
                                       base::OnceCallback<void(bool)> callback);

  // Returns whether the Android RECORD_AUDIO permission is granted.
  virtual bool HasMicOsPermission(ui::WindowAndroid* window_android);

  // Requests the Android RECORD_AUDIO permission. Runs `callback` with whether
  // it was granted.
  virtual void RequestMicOsPermission(ui::WindowAndroid* window_android,
                                      base::OnceCallback<void(bool)> callback);

  // Shows a snackbar saying the microphone permission is disabled.
  virtual void ShowMicDisabledSnackbar(ui::WindowAndroid* window_android);

  // Shows Chrome's dialog asking to let Gemini use the camera. Runs `callback`
  // with the user's answer.
  virtual void ShowCameraPermissionDialog(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(CameraDialogResult)> callback);

  // Returns whether the Android CAMERA permission is granted.
  virtual bool HasCameraOsPermission(ui::WindowAndroid* window_android);

  // Returns whether Android can still show its CAMERA permission prompt. It
  // stops showing it after the user denies it twice.
  virtual bool CanRequestCameraOsPermission(ui::WindowAndroid* window_android);

  // Requests the Android CAMERA permission. Runs `callback` with whether it was
  // granted.
  virtual void RequestCameraOsPermission(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(bool)> callback);

  // Shows a snackbar saying camera access is off. Its action opens Gemini
  // settings at the camera toggle if `open_glic_settings`, or Chrome's Android
  // app settings otherwise.
  virtual void ShowCameraDisabledSnackbar(ui::WindowAndroid* window_android,
                                          bool open_glic_settings);
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_ANDROID_GLIC_HELPER_ANDROID_H_
