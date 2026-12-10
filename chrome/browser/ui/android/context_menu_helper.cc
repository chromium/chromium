// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/context_menu_helper.h"

#include <cstdint>
#include <map>

#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_util.h"
#include "components/embedder_support/android/contextmenu/context_menu_builder.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "ui/android/view_android.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
#include "chrome/browser/extensions/extension_menu_model_android.h"
#include "ui/menus/simple_menu_model.h"
#endif  // BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/ContextMenuHelper_jni.h"

using base::android::JavaRef;
using base::android::ScopedJavaLocalRef;

ContextMenuHelper::ContextMenuHelper(content::WebContents* web_contents)
    : content::WebContentsUserData<ContextMenuHelper>(*web_contents) {
  JNIEnv* env = base::android::AttachCurrentThread();
  java_peer_id_ = Java_ContextMenuHelper_createAndGetPeerId(
      env, web_contents->GetJavaWebContents());
  CHECK_NE(java_peer_id_, 0);
}

ContextMenuHelper::~ContextMenuHelper() {
#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  extension_menu_model_.reset();
#endif  // BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ContextMenuHelper_destroy(env, GetJavaObject(env));
}

void ContextMenuHelper::ShowContextMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params) {
  JNIEnv* env = base::android::AttachCurrentThread();
  context_menu_params_ = params;
  gfx::NativeView view = GetWebContents().GetNativeView();

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  // Reset any previous menu model, in case a new menu is shown
  // before the old one was gracefully closed.
  extension_menu_model_.reset();
  extension_menu_model_ = std::make_unique<extensions::ExtensionMenuModel>(
      render_frame_host, params);
  extension_menu_model_->PopulateModel();
  ui::MenuModel* model_ptr = extension_menu_model_.get();
#else
  ui::MenuModel* model_ptr = nullptr;
#endif  // BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)

  const bool accepted = Java_ContextMenuHelper_showContextMenu(
      env, GetJavaObject(env),
      context_menu::BuildJavaContextMenuParams(context_menu_params_, model_ptr,
                                               render_frame_host),
      render_frame_host.GetJavaRenderFrameHost(), view->GetContainerView(),
      view->content_offset() * view->GetDipScale());
  if (accepted) {
    SetShowingContextMenu(true);
  }
}

void ContextMenuHelper::DismissContextMenu() {
  SetShowingContextMenu(false);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ContextMenuHelper_dismissContextMenu(env, GetJavaObject(env));
}

void ContextMenuHelper::OnContextMenuClosed() {
  SetShowingContextMenu(false);
  GetWebContents().NotifyContextMenuClosed(context_menu_params_.link_followed);
}

static void JNI_ContextMenuHelper_OnContextMenuClosed(
    JNIEnv* env,
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  if (auto* helper = ContextMenuHelper::FromWebContents(web_contents)) {
    helper->OnContextMenuClosed();
  }
}

void ContextMenuHelper::SetPopulatorFactory(
    const JavaRef<jobject>& jpopulator_factory) {
  SetShowingContextMenu(false);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ContextMenuHelper_setPopulatorFactory(env, GetJavaObject(env),
                                             jpopulator_factory);
}

void ContextMenuHelper::SetShowingContextMenu(bool showing) {
  if (showing_context_menu_ == showing) {
    return;
  }
  showing_context_menu_ = showing;
  GetWebContents().SetShowingContextMenu(showing);
}

ScopedJavaLocalRef<jobject> ContextMenuHelper::GetJavaObject(
    JNIEnv* env) const {
  auto java_obj = Java_ContextMenuHelper_getJavaObject(env, java_peer_id_);
  CHECK(!java_obj.is_null());
  return java_obj;
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(ContextMenuHelper);

DEFINE_JNI(ContextMenuHelper)
