// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_JS_JAVA_INTERACTION_JS_REPLY_PROXY_H_
#define ANDROID_WEBVIEW_BROWSER_JS_JAVA_INTERACTION_JS_REPLY_PROXY_H_

#include <optional>

#include "android_webview/browser_jni_headers/JsReplyProxy_shared_jni.h"
#include "base/memory/raw_ptr.h"
#include "content/public/android/content_public_browser_jni/MessagePayload_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace js_injection {
class WebMessageReplyProxy;
}

namespace android_webview {

class JsReplyProxy {
 public:
  explicit JsReplyProxy(js_injection::WebMessageReplyProxy* reply_proxy);

  JsReplyProxy(const JsReplyProxy&) = delete;
  JsReplyProxy& operator=(const JsReplyProxy&) = delete;

  ~JsReplyProxy();

  jni_zero::ScopedJavaLocalRef<JJsReplyProxy> GetJavaPeer();

  void PostMessage(JNIEnv* env, jni_zero::JavaRef<JMessagePayload> payload);

  void ExecuteJavaScript(
      JNIEnv* env,
      const std::u16string& java_script,
      jni_zero::JavaRef<JJavaScriptExecutionCallback> callback);

  // Returns whether the frame this proxy belongs to is cross-origin isolated,
  // or nullopt if there is no frame to post messages to.
  std::optional<bool> IsCrossOriginIsolated(JNIEnv* env);

 private:
  raw_ptr<js_injection::WebMessageReplyProxy> reply_proxy_;
  jni_zero::ScopedJavaGlobalRef<JJsReplyProxy> java_ref_;
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_JS_JAVA_INTERACTION_JS_REPLY_PROXY_H_
