// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_navigation_client.h"

#include "base/android/jni_string.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwNavigationClient_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace android_webview {

AwNavigationClient::AwNavigationClient(
    JNIEnv* env,
    jni_zero::JavaRef<JAwNavigationClient> obj)
    : java_ref_(env, obj) {}

AwNavigationClient::~AwNavigationClient() = default;

void AwNavigationClient::OnFirstContentfulPaint(
    content::Page& page,
    const base::TimeDelta& duration) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAwNavigationClient> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  obj->onFirstContentfulPaint(env, page.GetJavaPage(),
                              duration.InMilliseconds());
}

void AwNavigationClient::OnLargestContentfulPaint(
    content::Page& page,
    const base::TimeDelta& duration) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAwNavigationClient> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  obj->onLargestContentfulPaint(env, page.GetJavaPage(),
                                duration.InMilliseconds());
}

void AwNavigationClient::OnPerformanceMark(content::Page& page,
                                           std::string mark_name,
                                           const base::TimeDelta& mark_time) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAwNavigationClient> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  obj->onPerformanceMark(env, page.GetJavaPage(), mark_name,
                         mark_time.InMilliseconds());
}
}  // namespace android_webview
