// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/android/signin_bridge.h"

#include <string>

#include "base/android/callback_android.h"
#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/functional/callback.h"
#include "base/task/bind_post_task.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/profiles/profile.h"
#include "components/signin/public/base/signin_deep_link_payload_conversions.h"
#include "components/signin/public/base/signin_metrics.h"
#include "content/public/browser/web_contents.h"
#include "google_apis/gaia/core_account_id.h"
#include "ui/android/window_android.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/SigninBridge_jni.h"

using base::android::JavaRef;

void SigninBridge::StartAddAccountFlow(TabAndroid* tab,
                                       const std::string& prefilled_email,
                                       const GURL& continue_url,
                                       const std::string& extension_name) {
  if (!tab) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_startAddAccountFlow(
      env, tab->GetJavaObject(), prefilled_email, continue_url, extension_name);
}

void SigninBridge::OpenAccountManagementScreen(
    ui::WindowAndroid* window,
    signin::GAIAServiceType service_type) {
  CHECK(window, base::NotFatalUntil::M162);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_openAccountManagementScreen(env, window->GetJavaObject(),
                                                static_cast<int>(service_type));
}

void SigninBridge::OpenAccountPickerBottomSheetForWebSignin(
    content::WebContents* web_contents,
    const GURL& continue_url,
    const std::optional<CoreAccountId>& account_id) {
  TabAndroid* tab = TabAndroid::FromWebContents(web_contents);
  if (!tab) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_openAccountPickerBottomSheetForWebSignin(
      env, tab->GetJavaObject(), continue_url, account_id);
}

void SigninBridge::OpenAccountPickerBottomSheetForExtensions(
    content::WebContents* web_contents,
    const GURL& continue_url,
    const std::optional<CoreAccountId>& account_id,
    const std::string& extension_name,
    base::OnceClosure on_flow_finished) {
  on_flow_finished =
      base::BindPostTaskToCurrentDefault(std::move(on_flow_finished));
  TabAndroid* tab = TabAndroid::FromWebContents(web_contents);
  if (!tab) {
    std::move(on_flow_finished).Run();
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_openAccountPickerBottomSheetForExtensions(
      env, tab->GetJavaObject(), continue_url, account_id, extension_name,
      std::move(on_flow_finished));
}

void SigninBridge::StartUpdateCredentialsFlow(
    TabAndroid* tab,
    const GURL& continue_url,
    const CoreAccountId& account_to_reauth,
    const CoreAccountId& target_account_id) {
  if (!tab) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_startUpdateCredentialsFlow(env, tab->GetJavaObject(),
                                               continue_url, account_to_reauth,
                                               target_account_id);
}

void SigninBridge::WaitForCookiesAndRedirect(TabAndroid* tab,
                                             const GURL& continue_url,
                                             const CoreAccountId& account_id) {
  if (!tab) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_waitForCookiesAndRedirect(env, tab->GetJavaObject(),
                                              continue_url, account_id);
}

void SigninBridge::StartSigninDeepLinkFlow(
    ui::WindowAndroid* window,
    Profile* profile,
    const signin::SigninDeepLinkPayload& payload) {
  if (!window || !profile) {
    return;
  }
  CHECK(profile->IsRegularProfile());
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_startSigninDeepLinkFlow(env, window->GetJavaObject(),
                                            profile->GetJavaObject(), payload);
}

void SigninBridge::StartSigninAndHistorySyncFlow(
    ui::WindowAndroid* window,
    Profile* profile,
    signin_metrics::AccessPoint access_point) {
  if (!window || !profile) {
    return;
  }
  CHECK(profile->IsRegularProfile());
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_SigninBridge_startSigninAndHistorySyncFlow(
      env, window->GetJavaObject(), profile->GetJavaObject(),
      static_cast<int>(access_point));
}

DEFINE_JNI(SigninBridge)
