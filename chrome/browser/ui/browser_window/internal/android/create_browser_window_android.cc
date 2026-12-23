// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_window/public/create_browser_window.h"

#include "base/android/callback_android.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/notimplemented.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// These must be last.
#include "chrome/browser/ui/browser_window/internal/jni/AndroidBrowserWindowCreateParamsImpl_jni.h"
#include "chrome/browser/ui/browser_window/internal/jni/BrowserWindowCreatorBridge_jni.h"

BrowserWindowInterface* CreateBrowserWindow(
    BrowserWindowCreateParams create_params) {
  if (GetBrowserWindowCreationStatusForProfile(*create_params.profile) !=
      BrowserWindowInterface::CreationStatus::kOk) {
    return nullptr;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  const gfx::Rect& bounds = create_params.initial_bounds;

  // Transfer ownership of WebContents to Java. Java assumes ownership of
  // WebContents upon receiving it, wrapping it into a detached Tab or
  // destroying it on window creation failure.
  content::WebContents* raw_web_contents = create_params.web_contents.release();

  jni_zero::ScopedJavaLocalRef<JAndroidBrowserWindowCreateParams>
      j_create_params = AndroidBrowserWindowCreateParamsImplJni::create(
          env, static_cast<int>(create_params.type),
          create_params.profile->GetJavaObject(), bounds.x(), bounds.y(),
          bounds.right(), bounds.bottom(),
          static_cast<int>(create_params.initial_show_state), raw_web_contents);

  return BrowserWindowCreatorBridgeJni::createBrowserWindow(env,
                                                            j_create_params);
}

void CreateBrowserWindow(
    BrowserWindowCreateParams create_params,
    base::OnceCallback<void(BrowserWindowInterface*)> callback) {
  if (GetBrowserWindowCreationStatusForProfile(*create_params.profile) !=
      BrowserWindowInterface::CreationStatus::kOk) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), nullptr));
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  const gfx::Rect& bounds = create_params.initial_bounds;

  // Transfer ownership of WebContents to Java. Java assumes ownership of
  // WebContents upon receiving it, wrapping it into a detached Tab or
  // destroying it on window creation failure.
  content::WebContents* raw_web_contents = create_params.web_contents.release();

  jni_zero::ScopedJavaLocalRef<JAndroidBrowserWindowCreateParams>
      j_create_params = AndroidBrowserWindowCreateParamsImplJni::create(
          env, static_cast<int>(create_params.type),
          create_params.profile->GetJavaObject(), bounds.x(), bounds.y(),
          bounds.right(), bounds.bottom(),
          static_cast<int>(create_params.initial_show_state), raw_web_contents);

  // The callback will be invoked with the native pointer of the created browser
  // window. The pointer is represented as a int64_t in Java.
  base::OnceCallback<void(int64_t)> jlong_callback = base::BindOnce(
      [](base::OnceCallback<void(BrowserWindowInterface*)> cb, int64_t ptr) {
        auto* browser = reinterpret_cast<BrowserWindowInterface*>(ptr);
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                [](base::OnceCallback<void(BrowserWindowInterface*)> cb,
                   base::WeakPtr<BrowserWindowInterface> browser) {
                  std::move(cb).Run(browser.get());
                },
                std::move(cb),
                browser ? browser->GetWeakPtr()
                        : base::WeakPtr<BrowserWindowInterface>()));
      },
      std::move(callback));

  BrowserWindowCreatorBridgeJni::createBrowserWindowAsync(
      env, j_create_params,
      base::android::ToJniCallback<JLong>(std::move(jlong_callback)));
}

BrowserWindowInterface::CreationStatus GetBrowserWindowCreationStatusForProfile(
    Profile& profile) {
  if (profile.ShutdownStarted()) {
    return BrowserWindowInterface::CreationStatus::kErrorShuttingDown;
  }

  if (!IncognitoModePrefs::CanOpenBrowser(&profile) ||
      !profile.AllowsBrowserWindows() ||
      IsProfileDirectoryMarkedForDeletion(profile.GetPath())) {
    return BrowserWindowInterface::CreationStatus::kErrorProfileUnsuitable;
  }

  return BrowserWindowInterface::CreationStatus::kOk;
}

DEFINE_JNI(AndroidBrowserWindowCreateParamsImpl)
DEFINE_JNI(BrowserWindowCreatorBridge)
