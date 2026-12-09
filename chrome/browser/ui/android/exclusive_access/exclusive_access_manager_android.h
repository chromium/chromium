// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_MANAGER_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_MANAGER_ANDROID_H_

#include <memory>

#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "third_party/jni_zero/jni_zero.h"

class ExclusiveAccessContextAndroid;

// Exclusive Access Manager Android class is the Exclusive Access Manager
// wrapper used for synchronization of Pointer Lock, Keyboard Lock and
// Fullscreen features. The main responsibilities of EAM are to monitor which
// features are currently in use and when the features exit criteria are met
// (e.g. ESC key is pressed). This is done by a set of custom controllers for
// each feature.
// ExclusiveAccessManagerAndroid uses the ExclusiveAccessContextAndroid which
// as the delegate.
class ExclusiveAccessManagerAndroid {
 public:
  ExclusiveAccessManagerAndroid(
      JNIEnv* env,
      const jni_zero::JavaRef<jobject>& jeam,
      const jni_zero::JavaRef<jobject>& j_window_android,
      const jni_zero::JavaRef<jobject>& j_fullscreen_manager,
      const jni_zero::JavaRef<jobject>& j_activity_tab_provider);
  // Constructor for testing, bypasses JNI creation.
  explicit ExclusiveAccessManagerAndroid(
      std::unique_ptr<ExclusiveAccessContextAndroid> eac);
  ~ExclusiveAccessManagerAndroid();

  bool CanEnterFullscreenModeForTab(
      JNIEnv* env,
      const jni_zero::JavaRef<jobject>& jrender_frame_host_android);

  void EnterFullscreenModeForTab(
      JNIEnv* env,
      const jni_zero::JavaRef<jobject>& jrender_frame_host_android,
      bool prefersNavigationBar,
      bool prefersStatusBar,
      int64_t displayId);

  void ExitFullscreenModeForTab(
      JNIEnv* env,
      const jni_zero::JavaRef<jobject>& jweb_contents);

  void ToggleBrowserFullscreenMode(JNIEnv* env, bool user_initiated);

  // Restores browser fullscreen (Android immersive mode) across Activity
  // recreation without re-showing the exclusive access exit bubble.
  void RestoreBrowserFullscreenMode(JNIEnv* env);

  // Returns whether browser fullscreen (Android immersive mode) is active.
  bool IsFullscreenForBrowser(JNIEnv* env);

  bool IsFullscreenForTabOrPending(
      JNIEnv* env,
      const jni_zero::JavaRef<jobject>& jweb_contents);

  bool PreHandleKeyboardEvent(JNIEnv* env, int64_t nativeKeyEvent);

  // Translates an Android Escape key press/release (with Android `meta_state`
  // modifier bits) into a cross-platform `input::NativeWebKeyboardEvent` and
  // forwards it to `ExclusiveAccessManager::HandleUserKeyEvent()`. Used when
  // no `ContentView` has focus so key events do not reach `WebContents`.
  bool PreHandleEscapeKeyEvent(JNIEnv* env, bool is_key_down, int meta_state);

  void RequestKeyboardLock(JNIEnv* env,
                           const jni_zero::JavaRef<jobject>& jweb_contents,
                           bool escKeyLocked);

  void CancelKeyboardLockRequest(
      JNIEnv* env,
      const jni_zero::JavaRef<jobject>& jweb_contents);

  bool IsKeyboardLocked(JNIEnv* env);

  void RequestPointerLock(JNIEnv* env,
                          const jni_zero::JavaRef<jobject>& jweb_contents,
                          bool user_gesture,
                          bool last_unlocked_by_target);

  void LostPointerLock(JNIEnv* env);

  bool IsPointerLocked(JNIEnv* env);

  void ExitExclusiveAccess(JNIEnv* env);

  void ExitAllExclusiveAccess(JNIEnv* env);

  void HideExclusiveAccessBubble(JNIEnv* env);

  bool HasExclusiveAccess(JNIEnv* env);

  void OnTabDeactivated(JNIEnv* env,
                        const jni_zero::JavaRef<jobject>& jweb_contents);

  void OnTabDetachedFromView(JNIEnv* env,
                             const jni_zero::JavaRef<jobject>& jweb_contents);

  void OnTabClosing(JNIEnv* env,
                    const jni_zero::JavaRef<jobject>& jweb_contents);

  void ForceActiveTab(JNIEnv* env, const jni_zero::JavaRef<jobject>& j_tab);

  ExclusiveAccessManager& exclusive_access_manager_for_testing() {
    return eam_;
  }

 private:
  // Our global reference to the Java ExclusiveAccessManagerAndroid.
  base::android::ScopedJavaGlobalRef<jobject> j_eam_;
  std::unique_ptr<ExclusiveAccessContextAndroid> eac_;
  ExclusiveAccessManager eam_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_MANAGER_ANDROID_H_
