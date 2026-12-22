// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_context_menu_helper.h"

#include "android_webview/browser_jni_headers/AwContextMenuHelper_jni.h"
#include "components/embedder_support/android/contextmenu/context_menu_builder.h"
#include "content/public/browser/render_frame_host.h"
#include "ui/android/view_android.h"

namespace android_webview {

AwContextMenuHelper::AwContextMenuHelper(content::WebContents* web_contents)
    : content::WebContentsUserData<AwContextMenuHelper>(*web_contents) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_.Reset(env, AwContextMenuHelperJni::create(
                           env, web_contents->GetJavaWebContents()));
  DCHECK(!java_obj_.is_null());
}

AwContextMenuHelper::~AwContextMenuHelper() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_->destroy(env);
}

void AwContextMenuHelper::ShowContextMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  gfx::NativeView view = GetWebContents().GetNativeView();
  java_obj_->showContextMenu(
      env,
      context_menu::BuildJavaContextMenuParams(params, /*menu_model=*/nullptr,
                                               render_frame_host),
      view->GetContainerView());
}

void AwContextMenuHelper::DismissContextMenu() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_->dismissContextMenu(env);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(AwContextMenuHelper);

}  // namespace android_webview

DEFINE_JNI(AwContextMenuHelper)
