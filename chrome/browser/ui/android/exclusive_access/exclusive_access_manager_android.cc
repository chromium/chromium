// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "exclusive_access_manager_android.h"

#include <cstddef>
#include <utility>

#include "base/auto_reset.h"
#include "base/time/time.h"
#include "chrome/android/chrome_jni_headers/ExclusiveAccessManager_jni.h"
#include "chrome/browser/ui/android/exclusive_access/exclusive_access_context_android.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/events/android/event_flags_android.h"
#include "ui/events/blink/blink_event_util.h"
#include "ui/events/keycodes/keyboard_codes.h"

ExclusiveAccessManagerAndroid::ExclusiveAccessManagerAndroid(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& j_eam,
    const jni_zero::JavaRef<jobject>& j_window_android,
    const jni_zero::JavaRef<jobject>& j_fullscreen_manager,
    const jni_zero::JavaRef<jobject>& j_activity_tab_provider)
    : eac_(std::make_unique<ExclusiveAccessContextAndroid>(
          env,
          j_window_android,
          j_fullscreen_manager,
          j_activity_tab_provider)),
      eam_(eac_.get()) {
  j_eam_.Reset(j_eam);
}

ExclusiveAccessManagerAndroid::ExclusiveAccessManagerAndroid(
    std::unique_ptr<ExclusiveAccessContextAndroid> eac)
    : eac_(std::move(eac)), eam_(eac_.get()) {}

ExclusiveAccessManagerAndroid::~ExclusiveAccessManagerAndroid() {
  if (eac_ && j_eam_) {
    eac_->Destroy(jni_zero::AttachCurrentThread());
  }
}

void ExclusiveAccessManagerAndroid::HideExclusiveAccessBubble(JNIEnv* env) {
  eac_->HideExclusiveAccessBubble();
}

bool ExclusiveAccessManagerAndroid::CanEnterFullscreenModeForTab(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jrender_frame_host_android) {
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromJavaRenderFrameHost(
          jrender_frame_host_android);
  return eam_.fullscreen_controller()->CanEnterFullscreenModeForTab(rfh);
}

void ExclusiveAccessManagerAndroid::EnterFullscreenModeForTab(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jrender_frame_host_android,
    bool prefersNavigationBar,
    bool prefersStatusBar,
    int64_t displayId) {
  FullscreenTabParams fullscreen_tab_params{displayId, prefersNavigationBar,
                                            prefersStatusBar};
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromJavaRenderFrameHost(
          jrender_frame_host_android);
  eam_.fullscreen_controller()->EnterFullscreenModeForTab(
      rfh, fullscreen_tab_params);
}

void ExclusiveAccessManagerAndroid::ExitFullscreenModeForTab(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents) {
  content::WebContents* wc =
      content::WebContents::FromJavaWebContents(jweb_contents);
  // TODO(crbug.com/589554572): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(wc != nullptr);
  eam_.fullscreen_controller()->ExitFullscreenModeForTab(wc);
}

void ExclusiveAccessManagerAndroid::ToggleBrowserFullscreenMode(
    JNIEnv* env,
    bool user_initiated) {
  eam_.fullscreen_controller()->ToggleBrowserFullscreenMode(user_initiated);
}

void ExclusiveAccessManagerAndroid::RestoreBrowserFullscreenMode(JNIEnv* env) {
  // Suppress the exit bubble because the user is already in browser immersive
  // mode and only triggered an Activity recreation (e.g. dark theme toggle);
  // re-showing the exit hint would be redundant and diverges from Desktop
  // behavior.
  base::AutoReset<bool> suppress_bubble = eac_->SuppressBubbleUpdates();
  eam_.fullscreen_controller()->ToggleBrowserFullscreenMode(
      /*user_initiated=*/false);
}

bool ExclusiveAccessManagerAndroid::IsFullscreenForBrowser(JNIEnv* env) {
  return eam_.fullscreen_controller()->IsFullscreenForBrowser();
}

bool ExclusiveAccessManagerAndroid::HasExclusiveAccess(JNIEnv* env) {
  // Check `eac_->IsFullscreen()` (whether Java's FullscreenManager actually
  // entered persistent fullscreen, covering both tab fullscreen and browser
  // immersive mode) rather than `FullscreenController::IsTabFullscreen()`. If
  // Android refuses a cross-display requestFullscreen() (e.g. when the Activity
  // is in Android's WINDOWING_MODE_FULLSCREEN, a normal maximized non-floating
  // window where browser controls remain visible), native keeps
  // `tab_fullscreen_ = true` while Java never entered fullscreen, which would
  // otherwise cause the back-press handler to swallow back gestures.
  return eac_->IsFullscreen() ||
         eam_.pointer_lock_controller()->IsPointerLocked() ||
         eam_.keyboard_lock_controller()->IsKeyboardLockActive();
}

bool ExclusiveAccessManagerAndroid::IsFullscreenForTabOrPending(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents) {
  content::WebContents* wc =
      content::WebContents::FromJavaWebContents(jweb_contents);
  CHECK(wc != nullptr, base::NotFatalUntil::M162);

  auto state = eam_.fullscreen_controller()->GetFullscreenState(wc);

  return state.target_mode == content::FullscreenMode::kContent ||
         state.target_mode == content::FullscreenMode::kPseudoContent;
}

bool ExclusiveAccessManagerAndroid::PreHandleKeyboardEvent(
    JNIEnv* env,
    int64_t nativeKeyEvent) {
  return eam_.HandleUserKeyEvent(
      *reinterpret_cast<input::NativeWebKeyboardEvent*>(nativeKeyEvent));
}

bool ExclusiveAccessManagerAndroid::PreHandleEscapeKeyEvent(JNIEnv* env,
                                                            bool is_key_down,
                                                            int meta_state) {
  // Convert Android press/release and modifier bits into the cross-platform
  // NativeWebKeyboardEvent expected by ExclusiveAccessManager.
  const blink::WebInputEvent::Type type =
      is_key_down ? blink::WebInputEvent::Type::kRawKeyDown
                  : blink::WebInputEvent::Type::kKeyUp;
  const int modifiers = ui::EventFlagsToWebEventModifiers(
      ui::EventFlagsFromAndroidMetaState(meta_state));
  input::NativeWebKeyboardEvent native_event(type, modifiers,
                                             base::TimeTicks::Now());
  native_event.windows_key_code = ui::VKEY_ESCAPE;
  return eam_.HandleUserKeyEvent(native_event);
}

void ExclusiveAccessManagerAndroid::RequestKeyboardLock(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents,
    bool escKeyLocked) {
  content::WebContents* wc =
      content::WebContents::FromJavaWebContents(jweb_contents);
  CHECK_NE(wc, nullptr, base::NotFatalUntil::M162);
  eam_.keyboard_lock_controller()->RequestKeyboardLock(wc, escKeyLocked);
}

void ExclusiveAccessManagerAndroid::CancelKeyboardLockRequest(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents) {
  content::WebContents* wc =
      content::WebContents::FromJavaWebContents(jweb_contents);
  CHECK_NE(wc, nullptr, base::NotFatalUntil::M162);
  eam_.keyboard_lock_controller()->CancelKeyboardLockRequest(wc);
}

bool ExclusiveAccessManagerAndroid::IsKeyboardLocked(JNIEnv* env) {
  return eam_.keyboard_lock_controller()->IsKeyboardLockActive();
}

void ExclusiveAccessManagerAndroid::RequestPointerLock(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents,
    bool user_gesture,
    bool last_unlocked_by_target) {
  content::WebContents* wc =
      content::WebContents::FromJavaWebContents(jweb_contents);
  CHECK(wc != nullptr, base::NotFatalUntil::M162);
  eam_.pointer_lock_controller()->RequestToLockPointer(wc, user_gesture,
                                                       last_unlocked_by_target);
}

void ExclusiveAccessManagerAndroid::LostPointerLock(JNIEnv* env) {
  eam_.pointer_lock_controller()->ExitExclusiveAccessToPreviousState();
}

void ExclusiveAccessManagerAndroid::ExitExclusiveAccess(JNIEnv* env) {
  eam_.ExitExclusiveAccess();
}

void ExclusiveAccessManagerAndroid::ExitAllExclusiveAccess(JNIEnv* env) {
  // Suppress intermediate bubble updates (e.g. re-showing the browser
  // fullscreen snackbar between popping nested tab fullscreen and popping
  // browser immersive mode) while tearing down all exclusive access modes.
  base::AutoReset<bool> suppress_bubble_updates = eac_->SuppressBubbleUpdates();
  eam_.ExitExclusiveAccess();
  // In nested fullscreen (tab fullscreen on top of browser immersive mode),
  // the first ExitExclusiveAccess() call only pops tab fullscreen. When tearing
  // down all fullscreen (e.g. when the activity is hidden or when restoring the
  // window into desktop windowing mode), call again to also exit browser
  // immersive mode.
  if (eam_.fullscreen_controller()->IsFullscreenForBrowser()) {
    eam_.ExitExclusiveAccess();
  }
}

void ExclusiveAccessManagerAndroid::OnTabDeactivated(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents) {
  eam_.OnTabDeactivated(
      content::WebContents::FromJavaWebContents(jweb_contents));
}

void ExclusiveAccessManagerAndroid::OnTabDetachedFromView(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents) {
  eam_.OnTabDetachedFromView(
      content::WebContents::FromJavaWebContents(jweb_contents));
}

void ExclusiveAccessManagerAndroid::OnTabClosing(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jweb_contents) {
  eam_.OnTabClosing(content::WebContents::FromJavaWebContents(jweb_contents));
}

bool ExclusiveAccessManagerAndroid::IsPointerLocked(JNIEnv* env) {
  return eam_.pointer_lock_controller()->IsPointerLocked();
}

void ExclusiveAccessManagerAndroid::ForceActiveTab(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& j_tab) {
  eac_->ForceActiveTab(env, j_tab);
}

static jni_zero::JniUniquePtr<ExclusiveAccessManagerAndroid>
JNI_ExclusiveAccessManager_Init(
    JNIEnv* env,
    const jni_zero::JavaRef<jobject>& jeam,
    const jni_zero::JavaRef<jobject>& j_window_android,
    const jni_zero::JavaRef<jobject>& j_fullscreen_manager,
    const jni_zero::JavaRef<jobject>& j_activity_tab_provider) {
  return jni_zero::MakeUnique<ExclusiveAccessManagerAndroid>(
      env, jeam, j_window_android, j_fullscreen_manager,
      j_activity_tab_provider);
}

DEFINE_JNI(ExclusiveAccessManager)
