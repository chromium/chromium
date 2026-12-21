// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_CONTEXT_MENU_HELPER_H_
#define ANDROID_WEBVIEW_BROWSER_AW_CONTEXT_MENU_HELPER_H_

#include "android_webview/browser_jni_headers/AwContextMenuHelper_shared_jni.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/web_contents_user_data.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace android_webview {

class AwContextMenuHelper
    : public content::WebContentsUserData<AwContextMenuHelper> {
 public:
  AwContextMenuHelper(const AwContextMenuHelper&) = delete;
  AwContextMenuHelper& operator=(const AwContextMenuHelper&) = delete;

  ~AwContextMenuHelper() override;
  void ShowContextMenu(content::RenderFrameHost& render_frame_host,
                       const content::ContextMenuParams& params);

  void DismissContextMenu();

 private:
  explicit AwContextMenuHelper(content::WebContents* web_contents);
  friend class content::WebContentsUserData<AwContextMenuHelper>;

  jni_zero::ScopedJavaGlobalRef<JAwContextMenuHelper> java_obj_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_CONTEXT_MENU_HELPER_H_
