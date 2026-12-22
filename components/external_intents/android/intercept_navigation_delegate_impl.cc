// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/navigation_interception/intercept_navigation_delegate.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/external_intents/android/jni_headers/InterceptNavigationDelegateImpl_jni.h"

namespace external_intents {

static void JNI_InterceptNavigationDelegateImpl_AssociateWithWebContents(
    JNIEnv* env,
    jni_zero::JavaRef<JInterceptNavigationDelegateImpl> jdelegate,
    jni_zero::JavaRef<JWebContents> jweb_contents) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  content::WebContents* web_contents =
      content::WebContents::FromJavaWebContents(jweb_contents);
  // Upcast because generated JNI mirror types have a flat hierarchy.
  navigation_interception::InterceptNavigationDelegate::Associate(
      web_contents,
      std::make_unique<navigation_interception::InterceptNavigationDelegate>(
          env, jdelegate.As<JInterceptNavigationDelegate>(),
          /*escape_external_handler_value=*/true));
}

static void JNI_InterceptNavigationDelegateImpl_ClearWebContentsAssociation(
    jni_zero::JavaRef<JWebContents> jweb_contents) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  content::WebContents* web_contents =
      content::WebContents::FromJavaWebContents(jweb_contents);
  if (!web_contents) {
    return;
  }
  navigation_interception::InterceptNavigationDelegate::Associate(web_contents,
                                                                  nullptr);
}

static void JNI_InterceptNavigationDelegateImpl_OnSubframeAsyncActionTaken(
    JNIEnv* env,
    jni_zero::JavaRef<JWebContents> jweb_contents,
    jni_zero::JavaRef<JGURL> j_gurl) {
  content::WebContents* web_contents =
      content::WebContents::FromJavaWebContents(jweb_contents);
  navigation_interception::InterceptNavigationDelegate* delegate =
      navigation_interception::InterceptNavigationDelegate::Get(web_contents);
  CHECK(delegate);
  delegate->OnSubframeAsyncActionTaken(env, j_gurl);
}

}  // namespace external_intents

DEFINE_JNI(InterceptNavigationDelegateImpl)
