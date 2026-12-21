// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_HTTP_AUTH_HANDLER_H_
#define ANDROID_WEBVIEW_BROWSER_AW_HTTP_AUTH_HANDLER_H_

#include <memory>
#include <string>

#include "android_webview/browser_jni_headers/AwHttpAuthHandler_shared_jni.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/login_delegate.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace net {
class AuthChallengeInfo;
}

namespace android_webview {

// Bridges the Java class of the same name and content::LoginDelegate.
class AwHttpAuthHandler : public content::LoginDelegate {
 public:
  AwHttpAuthHandler(const net::AuthChallengeInfo& auth_info,
                    content::WebContents* web_contents,
                    bool first_auth_attempt,
                    content::LoginDelegate::LoginAuthRequiredCallback callback);
  ~AwHttpAuthHandler() override;

  // from AwHttpAuthHandler
  bool HandleOnUIThread(content::WebContents* web_contents);

  void Proceed(const std::u16string& username, const std::u16string& password);
  void Cancel();

 private:
  void Start();

  base::WeakPtr<content::WebContents> web_contents_;
  jni_zero::ScopedJavaGlobalRef<JAwHttpAuthHandler> http_auth_handler_;
  std::string host_;
  std::string realm_;
  content::LoginDelegate::LoginAuthRequiredCallback callback_;
  base::WeakPtrFactory<AwHttpAuthHandler> weak_factory_{this};
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_HTTP_AUTH_HANDLER_H_
